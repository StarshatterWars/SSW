# Private Linux economy test

The native C++ service runs independently of Unreal. Use a dedicated unprivileged account on an x86-64 Linux host. The December 16 archive was tested on Ubuntu 26.04 under WSL. For an older distribution build on that distribution or check the required glibc and libstdc++ versions first.

## Build and verify

From the SSW root with CMake 3.24 or later, Python 3 and a C++20 compiler, use a local build machine.

```sh
cmake -S EconomyServer -B build-linux -DCMAKE_BUILD_TYPE=Release
cmake --build build-linux --parallel 2
ctest --test-dir build-linux --output-on-failure
build-linux/EconomyBridgeTests Content/GameData Saved/Automation/EconomyWireFixture.json
python3 EconomyServer/tests/ue_service_tests.py "$PWD/build-linux/FractalEconomyTestService" "$PWD/Content/GameData" "$PWD/Saved/Automation/EconomyWireFixture.json"
bash EconomyServer/stage-linux.sh build-linux/FractalEconomy FractalEconomy-linux.tar.gz
```

## Start an isolated test world

Keep the service bound to loopback. Do not publish port 17881 or share authority.key with players. External testing requires a trusted game adapter. The service still assumes the adapter validates player identity and funds. Use an empty test state directory for the first run.

```sh
sha256sum --check SHA256SUMS
install -d -m 700 "$HOME/ssw-test-state"
./FractalEconomy --data "$PWD/GameData" --state "$HOME/ssw-test-state" --port 17881 --await-bootstrap
```

A fresh standby waits for the NPC bootstrap. Once active it advances the shared world without a connected player. Check the service status and checkpoint before reconnecting clients. Run one authority per world. The Linux process holds a per-user abstract socket and a state-directory lock. These locks cannot coordinate two separate hosts.

## Move a world

Stop the old writer cleanly, verify its last checkpoint and keep an offline backup. Copy the checkpoint and recovery files to the new private state directory. Recreate the local key at service startup. Verify the same world ID and a nondecreasing revision before switching the adapter. Keep the old host stopped until the new one has been shut down if rolling back.
