# QNX Vehicle Guardian

## Build and deployment

Build with QNX SDP 8.0 on Windows. Set `QNX_SDP_ENV` to the full path of the SDP's `qnxsdp-env.bat`, then run `deploy.bat` from this directory. The script compiles the QNX programs with `qcc` and copies them to `/tmp` on the VM. Set `VM_IP` before running it to override the default host-only address (`192.168.56.101`).

### Scheduling Latency Under CPU Load (VM timing, indicative)

| Priority Config | Late Ticks (>200 ms) | Max Tick Gap (ms) | Guardian State Transitions |
|---|---:|---:|---|
| CPU Hog OFF | 1 | 566 | t/o fault sequence exercised |
| CPU Hog ON (`load_hog 60 4`) | 0 | 137 | t/o fault sequence exercised |

**Summary:** With the CPU hog off, the 30-second fault sequence recorded 1 late tick and a 566 ms maximum tick gap. With `load_hog 60 4` active, the same sequence recorded 0 late ticks and a 137 ms maximum tick gap. These indicative VM measurements suggest the Guardian scheduling remained responsive under CPU load in this run.

## Timing (VirtualBox VM, indicative only)

Tick = 100 ms. Four 30 s runs, fresh guardian each time. Late tick = gap > 200 ms.

| Guardian priority | CPU hog (4 threads) | Late ticks | Max gap |
|---|---|---:|---:|
| 25 | on | 0 | 124 ms |
| 25 | off | 0 | 131 ms |
| default | on | 0 | 127 ms |
| default | off | 0 | 130 ms |

A CPU hog at default priority produced no measurable degradation. The VM cannot distinguish priority 25 from the default at this tick rate; the 25-30 ms above the tick is VM jitter. No real-time guarantee is claimed from these runs.

## Dashboard car demo

The dashboard uses a fixed-height desktop layout. Its car controls are simulation-only. Start is accepted only while the guardian reports `start=allowed`; starting automatically locks the doors. The interior door-release control unlocks them only while stationary. A Guardian problem releases the door locks until the fault clears; during normal operation, doors lock when the vehicle moves and unlock after the engine is off and the vehicle has stopped. Stop turns off the simulated engine and throttle, and the vehicle coasts down. The animated side profile shows speed, lights, door state, and guardian state.

`LOCKED` is a start interlock: it blocks starting and displays the cause until the fault clears and the guardian recovers. It is separate from the vehicle's automatic door locks.

The simulated Crash impact control is enabled only while moving. It latches `CRASHED`, cuts propulsion and speed to zero, deploys airbags, opens the doors for egress, activates hazards and backup reserve, and reports main voltage as 0 mV. Start attempts remain blocked until Reset. This is a software demonstration only; it does not control physical airbags, doors, or backup power.

When the simulated engine is on, speed is above zero, and the driver monitor is on, the guardian raises `DRIVER_UNRESPONSIVE` after 45 ticks (4.5 seconds) without a change to `driver_input_seq`. It holds the speed ceiling at the current speed without braking. The `input` command increments `driver_input_seq` only and clears the alert; the `monitor` command toggles monitoring, which defaults on. Turning monitoring off suppresses and clears the driver alert. The dashboard provides Driver input and Driver monitor buttons, shows the alert, and wraps event-log lines; optional Web Audio horn beeps can be enabled from the controls.

## Assumptions

- **ASSUMPTION:** A voltage above 15,500 mV is a surge.
- **ASSUMPTION:** A temperature above 1,100 deci-degrees C (110 C) is overheated.
- **ASSUMPTION:** The guardian timer tick is 100 ms.
- **ASSUMPTION:** Sensor data is missing after 5 ticks without an update.
- **ASSUMPTION:** A cause is confirmed after 10 consecutive ticks.
- **ASSUMPTION:** Diagnosis times out after 30 ticks.
- **ASSUMPTION:** A fault clears after 20 consecutive clear ticks.
- **ASSUMPTION:** The speed ceiling used for a general fault is 60 kph.
- **ASSUMPTION:** Driver input is unresponsive after 45 ticks (4.5 seconds).
