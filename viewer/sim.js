// ============================================================================
//  viewer/sim.js  --  replays the action log through the robot's own control
//                     loop, 10 ms at a time, on a field it cannot drive through
// ----------------------------------------------------------------------------
//  Three layers, and it matters which is which:
//
//    1. CONTROLLER -- class PID and the two move loops, transcribed line for
//       line from PID.cpp and drive.cpp, quirks included: no dt term, 10 ms
//       baked into the settle timers, previous_error starting at zero.
//       Nothing here is "improved".
//
//    2. PLANT -- stepChassis(). Voltage to wheel speed to motion. Exactly
//       three tunable constants, all in robot.js, all measurable.
//
//    3. WORLD -- collide.js. The robot stops at goals, loaders and walls, and
//       its encoders stop with it.
//
//  TWO HEADING FRAMES, and confusing them is the easiest bug in the project:
//    - the GYRO frame is what autons.cpp talks in. The gyro is never zeroed, so
//      it reads 0 wherever the robot happened to be placed.
//    - the FIELD frame is what the geometry needs, because obstacles sit at
//      fixed places on the field.
//  They differ by exactly the start orientation. st.h is a field heading;
//  st.hOff converts, once, at the top of each move.
//
//  TWO GENERATIONS OF THE TEMPLATE. v1.0/v1.1 (which our club uses) end every
//  move with stop(hold). v1.2 dropped that so moves can be chained, and the
//  motors keep running at their last voltage until something else commands
//  them. The build works out which one a project has; endMove() acts on it.
//
//  Re-running on a drag costs a few thousand ticks and is the price of the
//  robot no longer being able to drive through a goal.
// ============================================================================

const wrap180 = (a) => { while (a >= 180) a -= 360; while (a < -180) a += 360; return a; };
const clamp   = (v, lo, hi) => (v > hi ? hi : v < lo ? lo : v);
const wrap90  = (a) => { while (a >= 90) a -= 180; while (a < -90) a += 180; return a; };
const RAD = Math.PI / 180;

// ---------------------------------------------------------------------------
//  PID -- transcription of PID.cpp
// ---------------------------------------------------------------------------
class PID {
  constructor(error, kp, ki, kd, starti, settle_error = 0, settle_time = 0, timeout = 0) {
    this.error = error;
    this.kp = kp; this.ki = ki; this.kd = kd; this.starti = starti;
    this.settle_error = settle_error; this.settle_time = settle_time; this.timeout = timeout;
    this.accumulated_error = 0;
    this.previous_error = 0;          // NOT seeded with `error` -- same as the template
    this.output = 0;
    this.time_spent_settled = 0;
    this.time_spent_running = 0;
  }
  compute(error) {                                            // PID.cpp:22-42
    if (Math.abs(error) < this.starti) this.accumulated_error += error;
    if ((error > 0 && this.previous_error < 0) || (error < 0 && this.previous_error > 0))
      this.accumulated_error = 0;
    this.output = this.kp * error + this.ki * this.accumulated_error
                + this.kd * (error - this.previous_error);
    this.previous_error = error;
    if (Math.abs(error) < this.settle_error) this.time_spent_settled += 10;
    else this.time_spent_settled = 0;
    this.time_spent_running += 10;
    return this.output;
  }
  is_settled() {                                              // PID.cpp:45-53
    if (this.time_spent_running > this.timeout && this.timeout !== 0) return true;
    if (this.time_spent_settled > this.settle_time) return true;
    return false;
  }
  exitReason() {
    if (this.time_spent_settled > this.settle_time) return 'settled';
    if (this.time_spent_running > this.timeout && this.timeout !== 0) return 'timeout';
    return 'running';
  }
}

// ---------------------------------------------------------------------------
//  The plant, plus the world.
//
//  state: { x, y, h, sL, sR, encL, encR, t }  -- x,y,h are FIELD coordinates
//  sL/sR   wheel surface speeds, in/s
//  encL/R  what each side's encoder has counted, inches
//
//  Differential drive: forward speed is the mean of the two sides, turn rate
//  their difference over the track width. Left faster turns clockwise, which
//  in this convention increases heading -- matching the template's
//  drive_with_voltage(drive + heading, drive - heading).
// ---------------------------------------------------------------------------
function stepChassis(st, vL, vR, R, world) {
  const P = R.sim, dt = P.tick_ms / 1000;
  const vmax = P.vmax_in_s * P.load_factor;

  // drive + heading can ask one side for more than 12 V. The battery has no more.
  vL = clamp(vL, -12, 12); vR = clamp(vR, -12, 12);

  const tL = Math.abs(vL) < P.v_dead ? 0 : (vL / 12) * vmax;   // dead band
  const tR = Math.abs(vR) < P.v_dead ? 0 : (vR / 12) * vmax;

  const k = Math.min(1, dt / P.tau_s);                          // first-order lag
  st.sL += (tL - st.sL) * k;
  st.sR += (tR - st.sR) * k;

  const v = (st.sL + st.sR) / 2;
  const w = (st.sL - st.sR) / R.track_in;                       // rad/s, clockwise +

  const x0 = st.x, y0 = st.y, h0 = st.h;
  const hMid = (st.h * Math.PI / 180) + w * dt / 2;             // midpoint heading
  st.x += v * dt * Math.sin(hMid);
  st.y += v * dt * Math.cos(hMid);
  st.h += w * dt * 180 / Math.PI;

  // --- the world pushes back ------------------------------------------------
  let contact = null;
  if (world) {
    const vel = { x: (st.x - x0) / dt, y: (st.y - y0) / dt };
    contact = resolveContacts(st, R, world.obstacles, vel, world.skip);
    if (contact && contact.real && contact.square) squareUp(st, contact, v, dt);
  }

  // --- encoders follow what the robot ACTUALLY did ---------------------------
  // A stalled VEX drive barely rotates, so a blocked robot's encoders barely
  // count. That is what makes the distance PID sit at full voltage seeing no
  // progress until its timeout expires.
  const dx = st.x - x0, dy = st.y - y0;
  const dh = (st.h - h0) * Math.PI / 180;
  const advance = dx * Math.sin(hMid) + dy * Math.cos(hMid);
  st.encL += advance + dh * R.track_in / 2;
  st.encR += advance - dh * R.track_in / 2;

  // keep the speed state consistent with the motion that actually happened
  if (contact) {
    const av = advance / dt, aw = dh / dt;
    st.sL = av + aw * R.track_in / 2;
    st.sR = av - aw * R.track_in / 2;
  }

  st.t += P.tick_ms;
  return contact;
}

// DriveL.stop(hold) / DriveR.stop(hold): the wheels stop, and any open-loop
// voltage command from drive_with_voltage() ends with them.
function brake(st) { st.sL = 0; st.sR = 0; st.vL = 0; st.vR = 0; }

// How a move ends depends on the template's version: v1.0 brakes, v1.2 leaves
// the last voltage on the motors. Either way the next move may need to know
// which heading is being held.
function endMove(st, vL, vR, heading) {
  if (st.v12) { st.vL = vL; st.vR = vR; } else brake(st);
  st.held = heading;
}

const HANG_LIMIT_MS = 30000;                        // a timeout of 0 would loop forever

// Collects contacts during one move, keeping the most severe.
function noteContact(acc, c, t) {
  if (!c || !c.real) return acc;
  if (!acc || (!acc.unpredictable && (c.graze || !c.square))) {
    return { name: c.name, t, speed: c.speed, square: c.square,
             unpredictable: c.graze || !c.square };
  }
  return acc;
}

// ---------------------------------------------------------------------------
//  Move loops -- transcriptions of drive.cpp
// ---------------------------------------------------------------------------
function runDrive(st, a, R, ticks, moveIdx, world) {            // drive.cpp:191-225
  // The code's headings are GYRO headings, and the gyro reads 0 wherever the
  // robot was placed. st.h is a FIELD heading, because obstacles live on the
  // field. The two differ by exactly the start orientation, so every commanded
  // heading is converted once, here.
  //
  // drive_distance(d) names no heading. v1.0 holds the last one commanded; v1.2
  // holds whatever the robot is at when the move starts.
  const asked  = !a.no_heading ? a.heading_deg
               : st.v12 ? st.h - st.hOff
               : st.held !== null ? st.held : a.heading_deg;
  const target = asked + st.hOff;
  let vL = 0, vR = 0;

  const drivePID   = new PID(a.distance_in, a.drive_kp, a.drive_ki, a.drive_kd,
                             a.drive_starti, a.settle_error, a.settle_time, a.timeout);
  const headingPID = new PID(wrap180(target - st.h), a.heading_kp, a.heading_ki,
                             a.heading_kd, a.heading_starti);
  const startAvg = (st.encL + st.encR) / 2;
  const t0 = st.t;
  let hung = false, contact = null;

  while (!drivePID.is_settled()) {
    const avg = (st.encL + st.encR) / 2;
    const driveErr   = a.distance_in + startAvg - avg;
    const headingErr = wrap180(target - st.h);
    const dOut = clamp(drivePID.compute(driveErr),     -a.drive_max_v,   a.drive_max_v);
    const hOut = clamp(headingPID.compute(headingErr), -a.heading_max_v, a.heading_max_v);
    vL = dOut + hOut; vR = dOut - hOut;
    contact = noteContact(contact, stepChassis(st, vL, vR, R, world), st.t);
    ticks.push({ t: st.t, x: st.x, y: st.y, h: st.h, move: moveIdx, ik: st.ik, pl: st.plate });
    if (st.t - t0 >= HANG_LIMIT_MS) { hung = true; break; }
  }
  endMove(st, vL, vR, asked);

  const achieved = (st.encL + st.encR) / 2 - startAvg;
  return {
    type: 'drive', i: a.i, ms: st.t - t0,
    asked: a.distance_in, achieved, gap: a.distance_in - achieved,
    headingAsked: asked, headingEnd: st.h - st.hOff,
    headingGap: wrap180(target - st.h),
    exit: hung ? 'hung' : drivePID.exitReason(), timeout: a.timeout, contact,
  };
}

function runTurn(st, a, R, ticks, moveIdx, world) {             // drive.cpp:140-157
  const target = a.heading_deg + st.hOff;      // gyro heading -> field heading
  const pid = new PID(wrap180(target - st.h), a.turn_kp, a.turn_ki, a.turn_kd,
                      a.turn_starti, a.settle_error, a.settle_time, a.timeout);
  const t0 = st.t;
  let hung = false, contact = null, out = 0;

  while (!pid.is_settled()) {
    const err = wrap180(target - st.h);
    out = clamp(pid.compute(err), -a.turn_max_v, a.turn_max_v);
    contact = noteContact(contact, stepChassis(st, out, -out, R, world), st.t);
    ticks.push({ t: st.t, x: st.x, y: st.y, h: st.h, move: moveIdx, ik: st.ik, pl: st.plate });
    if (st.t - t0 >= HANG_LIMIT_MS) { hung = true; break; }
  }
  endMove(st, out, -out, a.heading_deg);

  return {
    type: 'turn', i: a.i, ms: st.t - t0,
    headingAsked: a.heading_deg, headingEnd: st.h - st.hOff,
    headingGap: wrap180(target - st.h),
    exit: hung ? 'hung' : pid.exitReason(), timeout: a.timeout, contact,
  };
}

// Swings: one side drives, the other holds -- a turn about one wheel.
// Transcribed from drive.cpp with its quirk intact: the output is clamped by
// turn_max_voltage (recorded as clamp_v), never by the swing's own
// swing_max_voltage parameter.
function runSwing(st, a, R, ticks, moveIdx, world) {              // drive.cpp:232-278
  const target = a.heading_deg + st.hOff;
  const pid = new PID(wrap180(target - st.h), a.swing_kp, a.swing_ki, a.swing_kd,
                      a.swing_starti, a.settle_error, a.settle_time, a.timeout);
  const t0 = st.t;
  let hung = false, contact = null, vL = 0, vR = 0;

  while (!pid.is_settled()) {
    const out = clamp(pid.compute(wrap180(target - st.h)), -a.clamp_v, a.clamp_v);
    // left:  DriveL.spin(fwd, out)      and DriveR holds
    // right: DriveR.spin(reverse, out)  and DriveL holds
    vL = a.side === 'left' ? out : 0;
    vR = a.side === 'left' ? 0 : -out;
    contact = noteContact(contact, stepChassis(st, vL, vR, R, world), st.t);
    ticks.push({ t: st.t, x: st.x, y: st.y, h: st.h, move: moveIdx, ik: st.ik, pl: st.plate });
    if (st.t - t0 >= HANG_LIMIT_MS) { hung = true; break; }
  }
  endMove(st, vL, vR, a.heading_deg);

  return {
    type: 'swing', side: a.side, i: a.i, ms: st.t - t0,
    headingAsked: a.heading_deg, headingEnd: st.h - st.hOff,
    headingGap: wrap180(target - st.h),
    exit: hung ? 'hung' : pid.exitReason(), timeout: a.timeout, contact,
  };
}

// ---------------------------------------------------------------------------
//  Moves that steer by odometry
//
//  drive_to_point(24, 24) means coordinates in the frame set_coordinates()
//  laid down: +Y is heading 0, +X is heading 90. codePos() converts the
//  robot's field position into it.
//
//  ASSUMPTION, and a real one: the odometry is perfect. The robot always knows
//  exactly where it is. A real one drifts, most of all without tracking wheels.
// ---------------------------------------------------------------------------
function codePos(st) {
  const o = st.odom, dx = st.x - o.fx, dy = st.y - o.fy, c = Math.cos(st.hOff * RAD), s = Math.sin(st.hOff * RAD);
  return { X: o.X + dx * c - dy * s, Y: o.Y + dx * s + dy * c };
}
// The same frame the other way round: a point in the code's coordinates -> field.
function toFieldPt(o, hOff, X, Y) {
  const u = X - o.X, v = Y - o.Y, c = Math.cos(hOff * RAD), s = Math.sin(hOff * RAD);
  return { x: o.fx + u * c + v * s, y: o.fy - u * s + v * c };
}
const bearing = (dX, dY) => Math.atan2(dX, dY) / RAD;                     // 0 = +Y, clockwise

// util.cpp in v1.2: has the robot crossed the line through the target,
// perpendicular to its line of approach?
const lineSettled = (X, Y, deg, p) => (Y - p.Y) * Math.cos(deg * RAD) <= -(X - p.X) * Math.sin(deg * RAD);
const minVoltage = (out, mn) => (out < 0 && out > -mn ? -mn : out > 0 && out < mn ? mn : out);
function scaled(d, h) {                               // left/right_voltage_scaling(): keep the ratio at 12 V
  const r = Math.max(Math.abs(d + h), Math.abs(d - h)) / 12;
  return r > 1 ? [(d + h) / r, (d - h) / r] : [d + h, d - h];
}

function runToPoint(st, a, R, ticks, moveIdx, world) {           // drive_to_point, and v1.2's drive_to_pose
  const pose = a.type === 'drive_to_pose';
  const here = () => st.h - st.hOff;
  let p = codePos(st);
  const dist0 = Math.hypot(a.x - p.X, a.y - p.Y), t0 = st.t;
  const drivePID   = new PID(dist0, a.drive_kp, a.drive_ki, a.drive_kd, a.drive_starti,
                             a.settle_error, a.settle_time, a.timeout);
  const headingPID = new PID(0, a.heading_kp, a.heading_ki, a.heading_kd, a.heading_starti);
  const lineDeg = pose ? a.heading_deg : bearing(a.x - p.X, a.y - p.Y);
  let prevLine = lineSettled(a.x, a.y, lineDeg, p);
  const side0 = pose && lineSettled(a.x, a.y, lineDeg + 90, p);
  let crossedCentre = false, crossedLine = false, hung = false, contact = null, vL = 0, vR = 0;

  while (!drivePID.is_settled()) {
    p = codePos(st);
    if (st.v12) {                                       // v1.0 has no such exit
      const line = lineSettled(a.x, a.y, lineDeg, p);
      if (line && !prevLine) { crossedLine = true; break; }
      prevLine = line;
    }
    const dist = Math.hypot(a.x - p.X, a.y - p.Y);
    let driveErr = dist, headingErr;
    if (pose) {                                         // chase a carrot behind the target
      if (lineSettled(a.x, a.y, lineDeg + 90, p) !== side0) crossedCentre = true;
      const back = a.lead * dist + a.setback;
      const cX = a.x - Math.sin(a.heading_deg * RAD) * back, cY = a.y - Math.cos(a.heading_deg * RAD) * back;
      driveErr   = Math.hypot(cX - p.X, cY - p.Y);
      headingErr = wrap180(bearing(cX - p.X, cY - p.Y) - here());
      if (driveErr < a.settle_error || crossedCentre || driveErr < a.setback) {
        headingErr = wrap180(a.heading_deg - here());
        driveErr = dist;
      }
    } else {
      headingErr = wrap180(bearing(a.x - p.X, a.y - p.Y) - here());
    }

    const scale = Math.cos(headingErr * RAD);           // facing away? drive backwards
    let dOut = drivePID.compute(driveErr) * scale;
    let hOut = headingPID.compute(wrap90(headingErr));
    if (!pose && driveErr < a.settle_error) hOut = 0;
    dOut = clamp(dOut, -Math.abs(scale) * a.drive_max_v, Math.abs(scale) * a.drive_max_v);
    hOut = clamp(hOut, -a.heading_max_v, a.heading_max_v);
    [vL, vR] = st.v12 ? scaled(minVoltage(dOut, a.drive_min_v), hOut) : [dOut + hOut, dOut - hOut];

    contact = noteContact(contact, stepChassis(st, vL, vR, R, world), st.t);
    ticks.push({ t: st.t, x: st.x, y: st.y, h: st.h, move: moveIdx, ik: st.ik, pl: st.plate });
    if (st.t - t0 >= HANG_LIMIT_MS) { hung = true; break; }
  }
  endMove(st, vL, vR, here());                          // v1.0: desired_heading = where it ended up

  p = codePos(st);
  const left = Math.hypot(a.x - p.X, a.y - p.Y);
  return {
    type: pose ? 'pose' : 'point', i: a.i, ms: st.t - t0,
    asked: dist0, achieved: dist0 - left, gap: left,
    headingAsked: pose ? a.heading_deg : undefined, headingEnd: here(),
    headingGap: pose ? wrap180(a.heading_deg - here()) : 0,
    exit: hung ? 'hung' : crossedLine ? 'arrived' : drivePID.exitReason(), timeout: a.timeout, contact,
  };
}

function runTurnToPoint(st, a, R, ticks, moveIdx, world) {
  const aim = () => { const p = codePos(st); return bearing(a.x - p.X, a.y - p.Y) + a.extra_deg; };
  const error = () => wrap180(aim() - (st.h - st.hOff));
  const pid = new PID(0, a.turn_kp, a.turn_ki, a.turn_kd, a.turn_starti, a.settle_error, a.settle_time, a.timeout);
  const t0 = st.t, asked = wrap180(aim());
  let hung = false, contact = null, out = 0;
  while (!pid.is_settled()) {
    out = clamp(pid.compute(error()), -a.turn_max_v, a.turn_max_v);
    contact = noteContact(contact, stepChassis(st, out, -out, R, world), st.t);
    ticks.push({ t: st.t, x: st.x, y: st.y, h: st.h, move: moveIdx, ik: st.ik, pl: st.plate });
    if (st.t - t0 >= HANG_LIMIT_MS) { hung = true; break; }
  }
  const gap = error();
  endMove(st, out, -out, st.h - st.hOff);
  return {
    type: 'aim', i: a.i, ms: st.t - t0,
    headingAsked: asked, headingEnd: wrap180(st.h - st.hOff), headingGap: gap,
    exit: hung ? 'hung' : pid.exitReason(), timeout: a.timeout, contact,
  };
}

// A wait. The robot normally sits still -- unless drive_with_voltage() left
// the drive pushing, in which case it keeps pushing through the wait, which is
// how routines commonly drive into a wall for a set time.
function runWait(st, ms, R, ticks, moveIdx, world) {
  const n = Math.round(ms / R.sim.tick_ms);
  let contact = null;
  for (let i = 0; i < n; i++) {
    if (st.vL || st.vR || st.sL || st.sR)
      contact = noteContact(contact, stepChassis(st, st.vL, st.vR, R, world), st.t);
    else
      st.t += R.sim.tick_ms;
    ticks.push({ t: st.t, x: st.x, y: st.y, h: st.h, move: moveIdx, ik: st.ik, pl: st.plate });
  }
  return contact;
}

// ---------------------------------------------------------------------------
//  The intake's state, from the team's OWN device names.
//
//  Which motor combination means "collecting" and which means "ejecting"
//  differs from robot to robot, so it is not written here: it comes from the
//  team's robot profile, e.g. for us
//      collect_when: { intake: "reverse", shooter: "stop" }
//      eject_when:   { intake: "reverse", shooter: "fwd" }
//  Each motor must be in the listed state; "spin" means either direction.
// ---------------------------------------------------------------------------
function ruleMatches(rule, motors) {
  if (Array.isArray(rule)) return rule.some(r => ruleMatches(r, motors));   // any of several
  const keys = rule ? Object.keys(rule) : [];
  if (!keys.length) return false;
  return keys.every(k => {
    const want = rule[k], have = motors[k.toLowerCase()] || 'stop';      // Intake or intake
    return want === 'spin' ? have !== 'stop' : have === want;
  });
}
function intakeMode(R, motors) {
  if (ruleMatches(R.intake.eject_when, motors))   return 2;
  if (ruleMatches(R.intake.collect_when, motors)) return 1;
  return 0;
}

// ---------------------------------------------------------------------------
//  The naive reading of the code, for comparison: "turn to h, then go d". No
//  dynamics, no obstacles. This is what the programmer MEANT; the simulation
//  is what the robot does. The gap between the two lines is the point.
// ---------------------------------------------------------------------------
function intentPath(log, start) {
  const pts = [{ x: start.x, y: start.y, h: start.h }];
  const v12 = (log.geometry || {}).template === '1.2';
  let x = start.x, y = start.y, h = start.h, hOff = start.h, odom = null;
  for (const a of log.actions) {
    if (a.type === 'set_heading' && odom) odom = { fx: x, fy: y, ...codePos({ x, y, hOff, odom }) };
    if (a.type === 'set_heading' || a.type === 'set_coordinates') hOff = h - a.heading_deg;
    if (a.type === 'set_coordinates') odom = { fx: x, fy: y, X: a.x, Y: a.y };
    if (odom && (a.type === 'drive_to_point' || a.type === 'drive_to_pose' || a.type === 'turn_to_point')) {
      const p = toFieldPt(odom, hOff, a.x, a.y);
      const face = Math.hypot(p.x - x, p.y - y) > 0.01 ? bearing(p.x - x, p.y - y) : h;
      if (a.type === 'turn_to_point') h = face + a.extra_deg;
      else {
        // it backs up when the point is behind it, so it ends facing the other way
        h = a.type === 'drive_to_pose' ? a.heading_deg + hOff
          : Math.abs(wrap180(face - h)) > 90 ? face + 180 : face;
        x = p.x; y = p.y;
      }
      pts.push({ x, y, h });
    }
    if (a.type === 'turn' || a.type === 'swing') { h = a.heading_deg + hOff; pts.push({ x, y, h }); }
    if (a.type === 'drive') {
      if (!(a.no_heading && (v12 || odom))) h = a.heading_deg + hOff;     // else: holds its heading
      const r = h * Math.PI / 180;
      x += a.distance_in * Math.sin(r);
      y += a.distance_in * Math.cos(r);
      pts.push({ x, y, h });
    }
  }
  return pts;
}

// ---------------------------------------------------------------------------
//  simulate(log, ROBOT, start, opts)
//
//    start      { x, y, h } where the robot is placed on the field
//    opts.hooks Set of action indices whose long-goal contact is INTENDED
//               (the descore hook entering the goal's top slot), so those
//               moves ignore long-goal collision
//
//  Returns { ticks, moves, events, spans, intent, duration_ms, contacts, abort,
//            pickups, releases, carried, capacity, vmax_in_s, overran }
//  Poses in `ticks` are already field coordinates. `spans` records, for every
//  action, when it started and ended and which line of code made it -- which
//  is what links the timeline to the code panel.
// ---------------------------------------------------------------------------
function simulate(log, R0, start, opts) {
  opts = opts || {};
  const hooks = opts.hooks || new Set();
  const obstacles = buildObstacles();

  // Free speed comes from the team's own code where it can: cartridge rpm x
  // wheel ratio x wheel circumference, all read from the Drive constructor in
  // their main.cpp. Only if the log lacks them does robot.js's figure stand.
  const g = log.geometry || {};
  // A project with no drive motors listed yet is taken to have blue cartridges.
  const vmax = (g.wheel_ratio > 0 && g.wheel_diameter_in > 0)
    ? (g.cartridge_rpm || 600) * g.wheel_ratio * Math.PI * g.wheel_diameter_in / 60
    : R0.sim.vmax_in_s;
  const R = { ...R0, sim: { ...R0.sim, vmax_in_s: vmax } };

  const st = { x: start.x, y: start.y, h: start.h, hOff: start.h,
               sL: 0, sR: 0, vL: 0, vR: 0, encL: 0, encR: 0, t: 0,
               ik: 0, motors: {}, plate: false,
               v12: g.template === '1.2',        // which template: see endMove()
               held: null,                       // heading the last move held, in the code's frame
               odom: null };                     // { field point, code point } once tracking starts
  const ticks = [{ t: 0, x: st.x, y: st.y, h: st.h, move: -1, ik: 0, pl: false }];
  const moves = [], events = [], contacts = [], spans = [];
  let abort = null;

  for (const a of log.actions) {
    const idx = moves.length, t0 = st.t;
    const world = { obstacles, skip: hooks.has(a.i) ? new Set(['longgoal']) : null };

    let m = null, waitContact = null;
    switch (a.type) {
      case 'drive': m = runDrive(st, a, R, ticks, idx, world); moves.push(m); break;
      case 'turn':  m = runTurn (st, a, R, ticks, idx, world); moves.push(m); break;
      case 'swing': m = runSwing(st, a, R, ticks, idx, world); moves.push(m); break;
      case 'wait':  waitContact = runWait(st, a.ms, R, ticks, idx - 1, world); break;

      case 'voltage':                       // drive_with_voltage(): keeps pushing
        st.vL = a.left_v; st.vR = a.right_v;
        break;

      case 'side_voltage':                  // chassis.DriveL.spin(...) and the like
        if (a.side === 'left') { st.vL = a.volts; if (a.mode === 'hold') st.sL = 0; }
        else                   { st.vR = a.volts; if (a.mode === 'hold') st.sR = 0; }
        break;

      case 'set_heading':
      case 'set_coordinates':
        // Re-zeroing the gyro: from here on, the code's headings are measured
        // from wherever the robot is now pointing, which reads as heading_deg.
        // It turns the odometry's axes too, but not the position it has reached.
        if (a.type === 'set_heading' && st.odom) st.odom = { fx: st.x, fy: st.y, ...codePos(st) };
        st.hOff = st.h - a.heading_deg;
        st.held = a.heading_deg;
        if (a.type === 'set_coordinates') st.odom = { fx: st.x, fy: st.y, X: a.x, Y: a.y };
        break;

      case 'drive_to_point':
      case 'drive_to_pose':
      case 'turn_to_point':
        // Odometry only runs if main.cpp chose a tracking setup and the routine
        // has called set_coordinates(). On the robot, without both, the position
        // never changes and the move chases a point it can never see itself reach.
        if (!g.odom || !st.odom) {
          abort = { move: a.i, name: a.type, t: st.t, reason: g.odom ? 'no-coordinates' : 'no-odom' };
        } else {
          m = (a.type === 'turn_to_point' ? runTurnToPoint : runToPoint)(st, a, R, ticks, idx, world);
          moves.push(m);
        }
        break;

      case 'holonomic_drive_to_pose':       // sideways motion: the plant has none
        abort = { move: a.i, name: a.type, t: st.t, reason: 'holonomic' };
        break;

      case 'motor':
        // The intake's mode comes from the team's own motor names and the
        // rules in their robot profile -- see intakeMode() above.
        st.motors[a.name.toLowerCase()] = a.action === 'stop' ? 'stop' : (a.dir === 'reverse' ? 'reverse' : 'fwd');
        st.ik = intakeMode(R, st.motors);
        events.push({ tick: ticks.length - 1, x: st.x, y: st.y, action: a });
        break;

      case 'pneumatic':
        // The plate is whichever pneumatic the profile names (for us,
        // matchload). The routine says when it goes out and comes back in.
        if (a.name === R.plate.pneumatic) st.plate = !!a.state;
        events.push({ tick: ticks.length - 1, x: st.x, y: st.y, action: a });
        break;

      default: break;                       // config / exit records move nothing
    }

    spans.push({ i: a.i, type: a.type, file: a.file, line: a.line, t0, t1: st.t });
    if (abort) break;

    const c = (m && m.contact) || waitContact;
    if (c) {
      contacts.push({ ...c, move: a.i, type: m ? m.type : 'wait' });
      if (c.unpredictable) {
        // An oblique or corner impact makes everything after it a guess.
        // Better to stop and say so than to draw a confident wrong path.
        abort = { move: a.i, name: c.name, t: c.t, reason: 'contact' };
        break;
      }
    }
  }

  const intake = computeIntake(ticks, R);

  return { ticks, moves, events, spans, contacts, abort, ...intake,
           vmax_in_s: vmax, overran: !!log.overran,
           intent: intentPath(log, start), duration_ms: st.t };
}

// ---------------------------------------------------------------------------
//  computeIntake
//
//  A deliberately thin model, and worth being clear about what it does and
//  does not claim.
//
//  CLAIMS: while the intake is running, these blocks passed through the
//  capture zone in front of the robot, in this order, at these times. That is
//  geometry, and it is checkable against the field.
//
//  DOES NOT CLAIM: that the robot actually got them. Whether a block is drawn
//  in depends on approach angle, roller grip and how the block is sitting --
//  none of which are modelled, and guessing would produce a confident picture
//  that is wrong. What the tool is really useful for is the opposite finding:
//  the wedge sweeping over empty floor, which means the path missed.
//
//  Ejecting (intake_high) releases blocks at a fixed rate; where they end up
//  is not modelled either, so they simply leave the robot.
// ---------------------------------------------------------------------------
function intakeWedge(p, R) {
  const I = R.intake;
  const near = I.width_in / 2;
  const far  = near + I.reach_in * Math.tan(I.side_deg * Math.PI / 180);
  const y0 = R.length_in / 2 - R.center_offset_in;   // the robot's front face
  const y1 = y0 + I.reach_in;
  const a = p.h * Math.PI / 180, ca = Math.cos(a), sa = Math.sin(a);
  // local (u = right, v = forward) -> field
  return [[-near, y0], [near, y0], [far, y1], [-far, y1]]
    .map(([u, v]) => ({ x: p.x + u * ca + v * sa, y: p.y - u * sa + v * ca }));
}

function pointInPoly(pt, poly) {
  let inside = false;
  for (let i = 0, j = poly.length - 1; i < poly.length; j = i++) {
    const a = poly[i], b = poly[j];
    if ((a.y > pt.y) !== (b.y > pt.y) &&
        pt.x < (b.x - a.x) * (pt.y - a.y) / (b.y - a.y) + a.x) inside = !inside;
  }
  return inside;
}

// The deployed plate: a low tongue reaching past the robot's front face. It is
// what has to overlap a loader tube before the stack can be drawn down.
function plateZone(p, R) {
  const w = R.intake.width_in / 2;
  const y0 = R.length_in / 2 - R.center_offset_in;
  const y1 = y0 + R.plate.reach_in;
  const a = p.h * Math.PI / 180, ca = Math.cos(a), sa = Math.sin(a);
  return [[-w, y0], [w, y0], [w, y1], [-w, y1]]
    .map(([u, v]) => ({ x: p.x + u * ca + v * sa, y: p.y - u * sa + v * ca }));
}

// Loaders, bottom block first -- a tube empties from the bottom.
function loaderStacks() {
  const out = [];
  for (const lx of FIELD.LOADER.x) for (const ly of FIELD.LOADER.y)
    out.push({ x: lx, y: ly, r: FIELD.LOADER.diameter / 2,
               ids: BLOCKS.filter(b => b.loader && b.x === lx && b.y === ly)
                          .sort((a, b) => a.stack - b.stack).map(b => b.id) });
  return out;
}

function polyHitsCircle(poly, cx, cy, r) {
  if (pointInPoly({ x: cx, y: cy }, poly)) return true;
  for (let i = 0, j = poly.length - 1; i < poly.length; j = i++) {
    const a = poly[i], b = poly[j];
    const vx = b.x - a.x, vy = b.y - a.y, L2 = vx * vx + vy * vy || 1;
    const t = Math.max(0, Math.min(1, ((cx - a.x) * vx + (cy - a.y) * vy) / L2));
    if (Math.hypot(cx - (a.x + t * vx), cy - (a.y + t * vy)) <= r) return true;
  }
  return false;
}

function computeIntake(ticks, R) {
  const cap = R.intake.capacity, rate = R.intake.release_ms, lrate = R.plate.loader_ms;
  const pickups = [];            // { id, tick, t, from: 'floor' | 'loader' }
  const releases = [];           // { tick, t }
  const carried = new Array(ticks.length).fill(0);
  const taken = new Set();
  const stacks = loaderStacks();
  let held = 0, ejectTimer = 0, loadTimer = 0, loading = null;

  for (let i = 0; i < ticks.length; i++) {
    const p = ticks[i];

    if (p.ik === 1 && held < cap) {
      // --- loose blocks swept off the floor --------------------------------
      const wedge = intakeWedge(p, R);
      for (const b of BLOCKS) {
        if (taken.has(b.id) || b.loader) continue;
        if (pointInPoly(b, wedge)) {
          taken.add(b.id); held++; pickups.push({ id: b.id, tick: i, t: p.t, from: 'floor' });
          if (held >= cap) break;
        }
      }
      // --- a loader stack drawn down, one block at a time ------------------
      // Needs the plate out: without it there is nothing under the tube for
      // the blocks to come down onto.
      if (p.pl && held < cap) {
        const zone = plateZone(p, R);
        const at = stacks.find(s => s.ids.some(id => !taken.has(id)) &&
                                    polyHitsCircle(zone, s.x, s.y, s.r));
        if (at) {
          if (loading !== at) { loading = at; loadTimer = 0; }
          loadTimer += R.sim.tick_ms;
          if (loadTimer >= lrate) {
            loadTimer = 0;
            const id = at.ids.find(x => !taken.has(x));      // lowest first
            if (id !== undefined) {
              taken.add(id); held++; pickups.push({ id, tick: i, t: p.t, from: 'loader' });
            }
          }
        } else { loading = null; loadTimer = 0; }
      } else { loading = null; loadTimer = 0; }
    } else {
      loading = null; loadTimer = 0;
    }

    if (p.ik === 2 && held > 0) {
      ejectTimer += R.sim.tick_ms;
      if (ejectTimer >= rate) { ejectTimer = 0; held--; releases.push({ tick: i, t: p.t }); }
    } else if (p.ik !== 1) {
      ejectTimer = 0;
    }
    carried[i] = held;
  }

  return { pickups, releases, carried, capacity: cap };
}
