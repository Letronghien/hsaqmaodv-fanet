# Simulation host

All simulations of this project run on one virtual machine; the account is used only for this project's runs.

| Item | Value (inventory of 2026-12-29) |
|---|---|
| Account and host | `thayhiendaytoan@ns3-uav` (Google Cloud, zone us-central1-a) |
| Operating system | Ubuntu 24.04.5 LTS, kernel 7.0.0-1021-gcp |
| CPU | AMD EPYC 7B12, 8 vCPUs (4 cores × 2 threads, 1 socket) |
| Memory | 31 GiB, no swap |
| Disk | 48 GB root file system, 43 GB free |
| Toolchain | GCC/G++ 13.3.0, CMake 3.28.3, Ninja 1.11.1, GNU Make 4.3, Git 2.43.0 |
| Python | 3.12.3 with NumPy 1.26.4, SciPy 1.11.4, Matplotlib 3.6.3 (pandas not installed and not used) |
| Simulator | ns-3.48 (isolated tree `~/tvqmaodv-fanet/ns-3-tvqmaodv`, optimized build profile) |
| Billing | per hour: every stage archives its results and powers the VM off (`docs/WORKFLOW.md`) |

Run settings derived from this host:

- Parallel runs: 8 (one single-threaded ns-3 process per vCPU).
- Memory guard: each run is limited to 3 GiB of address space, so that one faulty run cannot exhaust the memory of
  a host without swap; a run that exceeds the limit fails alone and is reported as failed.
- Earlier projects on the same VM (other ns-3 trees under the home directory) are not modified.

Manuscript wording (simulation environment): "All simulations were run with ns-3.48 (optimized build) on an
8-vCPU AMD EPYC 7B12 virtual machine with 31 GiB of memory running Ubuntu 24.04."
