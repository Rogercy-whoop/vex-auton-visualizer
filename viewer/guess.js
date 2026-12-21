// ============================================================================
//  viewer/guess.js  --  what a robot without a profile probably does
// ----------------------------------------------------------------------------
//  Which way an intake motor turns to COLLECT depends on how it was wired, so
//  no default can be right for everyone. What the code does show is which
//  combinations of intake motors a team ever runs. There are usually only two
//  or three, and one of them is collecting.
//
//  So this lists the combinations found in the routines and guesses: a routine
//  normally collects before it scores, so the one most routines START with is
//  collecting, and the rest are scoring. It is a guess, so the viewer shows it
//  and lets the user change it (the Robot section in viewer.js).
//
//  Only used when the project has no vexsim-profile.json.
// ============================================================================
const INTAKE_WORDS = /intake|roller|collect|shoot|score|convey|belt|hook|index|hopper|stor|outtake|uptake|stage/i;
const PLATE_WORDS  = /match|load|scrap|plate|tongue|tray/i;
const TAKES_TIME   = new Set(['drive', 'turn', 'swing', 'wait', 'drive_to_point', 'drive_to_pose', 'turn_to_point']);

function guessRobot(logs) {
  const routines = Object.values(logs).map(l => l.actions);
  const names = (type, ok) => [...new Set(routines.flat().filter(a => a.type === type && ok(a)).map(a => a.name))];

  const spun   = names('motor', a => a.action === 'spin');
  const likely = spun.filter(n => INTAKE_WORDS.test(n));
  const motors = likely.length ? likely : spun;

  const combos = new Map();               // "intake:reverse shooter:stop" -> { rule, first }
  for (const actions of routines) {
    const state = Object.fromEntries(motors.map(m => [m, 'stop']));
    let first = true;
    for (const a of actions) {
      if (a.type === 'motor' && a.name in state) state[a.name] = a.action === 'stop' ? 'stop' : a.dir;
      // intake.spin() then shooter.spin() passes through a state that lasts no
      // time, so look only when something takes time.
      if (!TAKES_TIME.has(a.type) || motors.every(m => state[m] === 'stop')) continue;
      const key = motors.map(m => m + ':' + state[m]).join(' ');
      if (!combos.has(key)) combos.set(key, { key, rule: { ...state }, first: 0 });
      if (first) { combos.get(key).first++; first = false; }
    }
  }
  const list = [...combos.values()].sort((a, b) => b.first - a.first);
  list.forEach((c, i) => { c.role = i === 0 ? 'collect' : 'score'; });

  const pneumatics = names('pneumatic', () => true);
  return { combos: list, pneumatics, plate: pneumatics.find(n => PLATE_WORDS.test(n)) || '' };
}
