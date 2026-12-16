# Singapore economy candidate SG1

Frozen 2026-12-16 for private x86-64 Linux testing. Use the exact archive below. A later rebuild requires its own identity and verification. The archive includes the native service, catalogs and licenses. It excludes world state, credentials, launcher and Unreal executables.

| File | SHA-256 |
| --- | --- |
| FractalEconomy-linux-x86_64-20261216-SG1.tar.gz | FE17E44B9FE378D93F00224E982B3FB8EB67117D13CCB160326C4BFB522C1157 |
| SHA256SUMS inside the archive | C78679E95F6EB9D65347097EDE8EBFD61392E53FF136822BF9958954E540D2F0 |

The [Linux runbook](LinuxTesting.md) describes startup and migration. SG1 uses the same economy rules and NPC schedules as the preceding checkpoint. Service changes cover process health, draining and checkpointing. A live world continues advancing while online. Take a separate final checkpoint during migration.

## Local lifecycle

The development launcher selects the verified Linux folder beside LocalEconomy under the user profile's Fractal Dev Games/FractalEconomy directory. Linux.sha256 pins its checksum list. The package runs with the default Ubuntu WSL user and the existing LocalEconomy directory on a default /mnt drive mount. Never remove these files to bypass a startup error. A configured remote endpoint disables local autostart. An existing native Windows instance must finish its normal shutdown before switching hosts.

One local service owns the Windows economy mutex and the Linux user and state-directory locks. A second launcher reuses the first heartbeat. Launcher retries are bounded with exponential backoff and jitter. The locks are local to the host. Do not start the Singapore writer until the local writer is stopped. Keep FractalVerse and arena StarServer lifetimes separate.

GET /livez reports process liveness. GET /readyz returns 503 during standby or when persistence is blocked. Wait for a healthy checkpoint and active NPC world before directing gameplay work to it. Do not restart a healthy standby on the basis of readiness alone. Allow time for checkpointing on SIGTERM. The authorized shutdown endpoint also waits for a checkpoint.

The service listens on loopback. A trusted adapter and a tested handoff are required for remote use. Do not publish the local HTTP endpoint to the internet.
