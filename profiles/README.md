# Robot profiles

A robot profile is the **only** thing a team fills in to use the simulator.
Everything else — PID gains, timeouts, wheel size, gearing, motor cartridge,
device names, the list of routines — is read from the team's own code.

A profile holds what the code *cannot* say: how big the robot is, how its
intake is shaped, and which motor combination means "collecting".

- [`117V.json`](117V.json) — ours, as a worked example
- [`TEMPLATE.json`](TEMPLATE.json) — copy this to start

Save your copy as **`vexsim-profile.json` in your VEXcode project folder** (next
to `src\` and `include\`) and the build picks it up automatically. Or pass it
explicitly with `-Profile`.

All distances are inches, all times milliseconds.

---

## Footprint

| field | meaning | how to get it |
|---|---|---|
| `length_in` | front to back, **bumpers included** | tape measure — this is what hits walls and goals |
| `width_in` | side to side, bumpers included | tape measure |
| `track_in` | centre of the left wheels to centre of the right wheels | tape measure; sets how sharply the robot turns |
| `center_offset_in` | how far the turning centre sits forward of the middle of the robot | usually `0` for a symmetric tank drive |

## `intake`

| field | meaning |
|---|---|
| `width_in` | width of the rollers at the front |
| `reach_in` | how far in front of the robot a block can be and still be caught (about 1.5 blocks is typical) |
| `side_deg` | how much the capture zone widens at each side |
| `capacity` | how many blocks the robot can hold at once |
| `release_ms` | time to eject one block |
| `collect_when` | the motor states that mean **collecting** |
| `eject_when` | the motor states that mean **ejecting** |

`collect_when` and `eject_when` use **your own device names** from
`robot-config.cpp`. Each listed motor must be in the given state:

- `"fwd"` — spinning forward
- `"reverse"` — spinning in reverse
- `"stop"` — stopped
- `"spin"` — spinning either way

Read them straight off your intake helper functions. Ours, from
`autofunction.cpp`:

```cpp
void intake_hold(int speed) { intake.spin(reverse, speed, pct); shooter.stop(); }          // collecting
void intake_high(int speed) { intake.spin(reverse, speed, pct); shooter.spin(forward, ...); } // ejecting
```

becomes

```json
"collect_when": { "intake": "reverse", "shooter": "stop" },
"eject_when":   { "intake": "reverse", "shooter": "fwd" }
```

A single-motor intake is simpler still:

```json
"collect_when": { "roller": "fwd" },
"eject_when":   { "roller": "reverse" }
```

## `plate`

For robots that draw blocks out of a loader with a deployable plate. Leave
`pneumatic` empty (`""`) if yours does not.

| field | meaning |
|---|---|
| `pneumatic` | the `digital_out` that deploys it, by its name in `robot-config.cpp` |
| `reach_in` | how far it sticks out past the front of the robot |
| `collides` | `false` if it sits low enough to slide under a loader tube |
| `loader_ms` | time to draw one block down out of a loader |

## `sim` — the drivetrain model

The only physics in the simulator. Leave these at the defaults unless you have
measured your robot.

| field | meaning |
|---|---|
| `load_factor` | fraction of free speed the robot reaches carrying its own weight |
| `tau_s` | how quickly it gets up to speed (time constant, seconds) |
| `v_dead` | the voltage below which the drive does not move at all |

The robot's free speed is **not** in the profile: it is worked out from the
motor cartridge, gear ratio and wheel diameter in your `main.cpp`.

---

## `starts` — where each routine begins (optional)

Each routine's start placement, so anyone opening the viewer sees it run from
the right spot rather than from a corner. The first entry is the routine's
default.

```json
"starts": {
  "zuo": [{ "name": "red left", "x": 24.5, "y": 83.5, "h": 90, "mirror": "blue left" }]
}
```

`x`, `y` and `h` are the numbers in the viewer's start-pose boxes. The easiest
way to get them is to place the robot, then **Copy link to this view** and read
them from the link. `mirror` (optional) adds the other alliance's matching
start: the same pose turned 180° about the field centre.

---

## What the simulator cannot handle yet

- **Holonomic drives.** `holonomic_drive_to_pose()` moves sideways, which the
  drivetrain model cannot. The path ends at that line.
- **Sensors.** Every sensor reads zero. The viewer lists each line of a routine
  that reads one. A `waitUntil()` on a sensor usually never finishes; the build
  stops such a routine after three minutes of simulated waiting and says so.
- **Odometry error.** Moves like `drive_to_point()` are simulated with perfect
  odometry. They need a tracking setup in `main.cpp` and a call to
  `set_coordinates()`, as on the robot; without both, the path ends there.
- **`spinFor()` and background tasks.** Noted with their line numbers, not run.
