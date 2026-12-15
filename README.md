# Vehicle Guardian - Fault-Tolerant Safety Supervisor & Post-Crash Egress System on QNX 8.0

**Vehicle Guardian** is a real-time automotive safety supervisor built natively on the **QNX Neutrino 8.0 RTOS**. It combines QNX microkernel process isolation, synchronous IPC (`MsgSend`/`MsgReceive`), a POSIX Resource Manager (`/dev/guardian`), and a 64-bit FNV-1a event hash chain to enforce safe vehicle states, prevent post-crash occupant entrapment, and maintain tamper-evident demonstration logs.

> **Hands-On Walkthrough:** Follow the step-by-step [Vehicle Guardian Codelab](CODELAB.md) to deploy on QNX 8.0, run fault-injection experiments, and verify the hash-chained event log.

---

## Key Capabilities

- **Microkernel Process Isolation:** Core safety supervision (`guardian`), sensor telemetry (`sensor_sim`), vehicle actuation (`vehicle_sim`), and POSIX device exposure (`guardian_rm`) run as independent user-space processes, so a sensor-process crash does not crash the safety supervisor.
- **Engine-Start Auto-Lock & Post-Crash Airbag Egress:**
  - **Automatic Cabin Security:** Doors default to `FREE` when the engine is off and transition to `LOCKED` upon engine start, while preserving manual interior exit.
  - **Crash Impact → Airbag → Auto-Open Doors:** Collision detection cuts propulsion to `0 kph`, triggers simulated airbag deployment, and overrides door locks to open/unlatch the doors for occupant escape and first-responder access.
  - **Backup Capacitor Reserve Power:** Simulates dedicated reserve capacitor power so door-open state, hazard alarms, `/dev/guardian` telemetry, and crash logging remain active if main battery voltage drops to `0V`.
- **Multi-Fault Protection & Driver Watchdog:** Detects engine overheat, voltage surges, silent or killed sensors, and driver unresponsiveness with a 4.5-second escalation window and safe acceleration lockout.
- **Native QNX Resource Manager (`/dev/guardian`):** Exposes live vehicle telemetry, door and airbag state, and reserve-power status through a standard POSIX device file readable with utilities such as `cat /dev/guardian`.
- **Tamper-Evident Audit Trail (`verify_log.py`):** Records state transitions, fault injections, and crash-egress events in an FNV-1a hash-chained log (`guardian_events.log`) with offline verification.
- **Live Operator Dashboard (`dashboard.py`):** Zero-dependency local web console at [http://127.0.0.1:8080](http://127.0.0.1:8080), featuring a live side-profile vehicle visualizer, vehicle controls, and one-click fault injection.

---

## System Architecture

```text
+-------------------+     MsgSend (IPC)      +----------------------+
|   sensor_sim      | ---------------------> |                      |
+-------------------+                        |       guardian       |
                                             | (Safety Supervisor & |
+-------------------+     MsgSend (IPC)      |  Hash-Chain Logger)  |
|   vehicle_sim     | <--------------------> |                      |
+-------------------+                        +----------+-----------+
                                                        |
                                            Shared State / IPC
                                                        v
+-------------------+     TCP / SSH          +----------------------+
|   dashboard.py    | <--------------------> |     guardian_rm      |
| (Web UI :8080)    |                        |   (/dev/guardian)    |
+-------------------+                        +----------------------+
                                                        |
                                                        v
                                               TCP ports 9000-9002
```

The dashboard polls TCP port `9000` for status, port `9001` for sensor controls, and port `9002` for vehicle controls.

---

## VM IP and Ports

| Service | Address | Purpose |
|---|---|---|
| Guardian status | `192.168.56.101:9000` | Live status and telemetry |
| Sensor simulator | `192.168.56.101:9001` | Fault injection and sensor status |
| Vehicle simulator | `192.168.56.101:9002` | Engine, throttle, doors, crash, and monitor controls |
| Dashboard | `127.0.0.1:8080` | Local operator web UI |

---

## QNX VM

Build and deploy the native binaries from Windows:

```bat
cd C:\Users\INEWTON\Desktop\qnx\guardian
deploy.bat
```

SSH into the VM using the project's legacy QNX SSH settings:

```bat
ssh -c aes128-ctr -o MACs=hmac-sha2-256 root@192.168.56.101
```

Start the stack on the VM:

```sh
/tmp/guardian 25 >/tmp/guardian.out 2>&1 &
/tmp/guardian_rm >/tmp/guardian_rm.out 2>&1 &
/tmp/sensor_sim >/tmp/sensor.out 2>&1 &
/tmp/vehicle_sim >/tmp/vehicle.out 2>&1 &
```

Keep the processes running from separate VM shells if interactive output is needed, or launch them as background processes for dashboard use.

---

## Dashboard

From Windows:

```bat
cd C:\Users\INEWTON\Desktop\qnx\guardian
python dashboard.py
```

Open [http://127.0.0.1:8080](http://127.0.0.1:8080).

---

## Dashboard Behavior

The dashboard uses a fixed-height desktop layout. Its car controls are simulation-only.

- Start is accepted only while Guardian reports `start=allowed`. Starting automatically locks the doors.
- Interior door release unlocks the doors only while the vehicle is stationary.
- Guardian faults release door locks until the fault clears.
- Normal operation locks doors when the vehicle moves and unlocks them after the engine is off and the vehicle stops.
- Stop turns off the simulated engine and throttle; the vehicle coasts down.
- The side-profile view displays speed, lights, door state, and Guardian state.

`LOCKED` is a start interlock: it blocks starting and displays the cause until the fault clears and Guardian recovers. It is separate from the vehicle's automatic door locks.

The simulated Crash impact control is enabled only while moving. It latches `CRASHED`, cuts propulsion and speed to zero, deploys airbags, opens the doors for egress, activates hazards and backup reserve, and reports main voltage as `0 mV`. Start attempts remain blocked until Reset. This is a software demonstration only; it does not control physical airbags, doors, or backup power.

When the simulated engine is on, speed is above zero, and the driver monitor is on, Guardian raises `DRIVER_UNRESPONSIVE` after 45 ticks (4.5 seconds) without a change to `driver_input_seq`. It holds the speed ceiling at the current speed without braking.

- `input` increments `driver_input_seq` and clears the alert.
- `monitor` toggles monitoring, which defaults on.
- Turning monitoring off suppresses and clears the driver alert.
- Optional Web Audio horn beeps can be enabled from the dashboard controls.

---

## Audit Log Verification

Review the hash-chained event log:

```bat
python verify_log.py guardian_events.log
```

The verifier checks each SHA-256 chain link and reports whether the log is intact.

---

## Assumptions

- **ASSUMPTION:** A voltage above 15,500 mV is a surge.
- **ASSUMPTION:** A temperature above 1,100 deci-degrees C (110 C) is overheated.
- **ASSUMPTION:** The Guardian timer tick is 100 ms.
- **ASSUMPTION:** Sensor data is missing after 5 ticks without an update.
- **ASSUMPTION:** A cause is confirmed after 10 consecutive ticks.
- **ASSUMPTION:** Diagnosis times out after 30 ticks.
- **ASSUMPTION:** A fault clears after 20 consecutive clear ticks.
- **ASSUMPTION:** The speed ceiling used for a general fault is 60 kph.
- **ASSUMPTION:** Driver input is unresponsive after 45 ticks (4.5 seconds).
