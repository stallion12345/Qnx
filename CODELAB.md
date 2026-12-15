# Codelab: Testing the Vehicle Guardian on QNX 8.0

## Overview

In this hands-on codelab, you will deploy and test **Vehicle Guardian**, a fault-tolerant automotive safety supervisor running natively on **QNX Neutrino 8.0**. You will verify process isolation, live telemetry, fault escalation, post-crash occupant egress, and the event log's hash chain.

### What You Will Learn

1. How microkernel process isolation separates the safety supervisor from the sensor, vehicle, and resource-manager processes.
2. How synchronous QNX message-passing IPC distributes telemetry and control data.
3. How deterministic 100 ms ticks confirm faults and trigger recovery.
4. How a crash cuts propulsion, deploys simulated airbags, and unlocks doors.
5. How `verify_log.py` detects modifications to the FNV-1a hash-chained event log.

## Step 1: Review the Architecture

The project runs four primary user-space processes:

```text
+-------------------+     MsgSend / MsgReceive     +----------------------+
| sensor_sim        | ----------------------------> | guardian             |
| sensors, faults   |                               | safety state machine |
+-------------------+                               | event hash chain     |
                                                    +----------+-----------+
+-------------------+     MsgSend / MsgReceive                  |
| vehicle_sim       | <------------------------------------------+
| engine, doors     |                                            |
+-------------------+                                            v
                                                    +----------------------+
| dashboard.py      | <----- TCP 9000 / 9001 / 9002 | guardian_rm          |
| web UI :8080      |                               | /dev/guardian        |
+-------------------+                               +----------------------+
```

| Process | Role |
|---|---|
| `guardian` | Runs the 100 ms safety supervisor, enforces state transitions, and writes `guardian_events.log`. |
| `guardian_rm` | Registers `/dev/guardian` and exposes live state through POSIX device-file reads. |
| `sensor_sim` | Supplies battery voltage, temperature, impact, and other simulated telemetry. |
| `vehicle_sim` | Supplies engine, speed, throttle, door, airbag, hazard, and reserve-power state. |
| `dashboard.py` | Provides the local browser operator interface on port `8080`. |

## Step 2: Prerequisites

Before starting, ensure you have:

- QNX SDP 8.0 with `qnxsdp-env.bat` configured.
- A QNX 8.0 target or VM reachable at `192.168.56.101`.
- SSH access to the target.
- Python 3.9 or newer on the host for `dashboard.py` and `verify_log.py`.

## Step 3: Build and Deploy

The deployment script builds the native binaries and copies them to `/tmp` on the QNX target.

On Windows:

```bat
deploy.bat
```

The script also builds `load_hog` and `ui`. Their source files are not required for the core dashboard procedure.

You can manually connect to the target with the legacy SSH settings used by this project:

```bat
ssh -c aes128-ctr -o MACs=hmac-sha2-256 root@192.168.56.101
```

Stop stale processes and start the core stack on the QNX target:

```sh
slay -f guardian guardian_rm sensor_sim vehicle_sim
/tmp/guardian 25 >/tmp/guardian.out 2>&1 &
/tmp/guardian_rm >/tmp/guardian_rm.out 2>&1 &
/tmp/sensor_sim >/tmp/sensor.out 2>&1 &
/tmp/vehicle_sim >/tmp/vehicle.out 2>&1 &
```

## Step 4: Verify `/dev/guardian`

In the QNX SSH shell, run:

```sh
cat /dev/guardian
```

Expected fields include the Guardian state, `start` status, cause, telemetry values, speed, door state, and tick counters.

## Step 5: Launch the Operator Dashboard

The default target address is configured in `dashboard.py`. Update `VM_IP` if your VM uses another address.

From Windows:

```bat
cd C:\Users\INEWTON\Desktop\qnx\guardian
python dashboard.py
```

Open <http://127.0.0.1:8080>.

The dashboard communicates with:

- `9000`: Guardian status
- `9001`: Sensor simulator controls
- `9002`: Vehicle simulator controls

## Step 6: Run the Safety Experiments

Keep `/dev/guardian` open in one SSH terminal while using the dashboard.

### Experiment A: Engine Start and Door Interlock

1. Confirm that the engine is off, the doors are free, and `start=allowed`.
2. Start the engine and increase throttle.
3. As speed rises above `0 kph`, Guardian should switch the doors to `LOCKED`.
4. Bring the vehicle to `0 kph` before using the interior-door release.

### Experiment B: Overheat or Voltage Surge

1. With the vehicle moving, inject an engine overheat or voltage surge.
2. Wait for 10 consecutive fault ticks (`1.0 s`).
3. Guardian should confirm the fault, release door locks, and impose the general fault speed ceiling of `60 kph`.
4. Clear the fault and wait for 20 consecutive clear ticks (`2.0 s`) to release a stationary `LOCKED` interlock.

The project thresholds are:

- Engine overheat: above `1,100` deci-degrees C (`110 C`)
- Voltage surge: above `15,500 mV`
- Fault confirmation: 10 ticks
- Fault recovery: 20 ticks
- Diagnosis timeout: 30 ticks

### Experiment C: Driver Unresponsiveness

1. Start the engine and raise speed above `0 kph`.
2. Leave the driver monitor enabled.
3. Stop sending driver input.
4. After 45 ticks (`4.5 s`), Guardian should raise `DRIVER_UNRESPONSIVE` and prevent acceleration.
5. Click **Driver Input** to increment `driver_input_seq` and clear the alert.

Turning the monitor off suppresses and clears the driver watchdog alert.

### Experiment D: Crash and Post-Crash Egress

1. Accelerate above `0 kph`.
2. Trigger **Crash Impact**.
3. Verify that:
   - Guardian enters `CRASHED`.
   - Propulsion and speed are cut to `0 kph`.
   - Simulated airbags deploy.
   - Hazards activate.
   - Doors switch to the crash-open/unlocked state.
   - Main voltage changes to `0 mV`.
   - Reserve power keeps the supervisor and logging active.
   - Start remains blocked until **Reset** is issued.

This is a software simulation. It does not control physical vehicles, airbags, doors, or power systems.

## Step 7: Verify Microkernel Fault Isolation

From the QNX shell, stop the sensor simulator:

```sh
slay -f sensor_sim
```

Observe `/dev/guardian` and the dashboard. The Guardian process should remain running. After 5 ticks (`500 ms`) without sensor updates, Guardian should report a missing-sensor fault.

Restart the sensor simulator:

```sh
/tmp/sensor_sim >/tmp/sensor.out 2>&1 &
```

Observe recovery after the configured clear-tick count.

## Step 8: Verify the Event Log

Copy the target log to the host:

```bat
scp -O -c aes128-ctr -o MACs=hmac-sha2-256 root@192.168.56.101:/tmp/guardian_events.log .
```

Run the offline verifier:

```bat
python verify_log.py guardian_events.log
```

Expected output:

```text
OK: <N> events, chain intact
```

The implementation uses FNV-1a as a 64-bit hash chain, matching both `guardian.c` and `verify_log.py`. It is a tamper-evidence mechanism for this demonstration, not a cryptographic SHA-256 signature.

### Optional Tamper Test

1. Make a one-character change in `guardian_events.log`.
2. Run `python verify_log.py guardian_events.log`.
3. The verifier should report the exact line that breaks the hash chain.

## Summary

| Parameter | Threshold or Timing |
|---|---|
| Supervisor tick | `100 ms` |
| Missing sensor heartbeat | `5 ticks` / `500 ms` |
| Fault confirmation | `10 ticks` / `1.0 s` |
| Fault recovery | `20 ticks` / `2.0 s` |
| Diagnosis timeout | `30 ticks` / `3.0 s` |
| Driver watchdog | `45 ticks` / `4.5 s` |
| General fault speed ceiling | `60 kph` |
