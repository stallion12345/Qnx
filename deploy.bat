@echo off
if not defined QNX_SDP_ENV (
  echo Set QNX_SDP_ENV to the full path of qnxsdp-env.bat.
  exit /b 1
)
if not defined VM_IP set "VM_IP=192.168.56.101"
call "%QNX_SDP_ENV%" >nul || (echo QNX SDP setup failed & exit /b 1)
for %%f in (guardian sensor_sim vehicle_sim load_hog ui guardian_rm) do (
  qcc -o %%f %%f.c -lsocket || (echo BUILD FAILED: %%f & exit /b 1)
)
scp -O -c aes128-ctr -o MACs=hmac-sha2-256 guardian sensor_sim vehicle_sim load_hog ui guardian_rm root@%VM_IP%:/tmp
echo DONE
