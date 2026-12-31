# Workflow

```
Windows (VS Code)                         GitHub                      VM ns3-uav (thayhiendaytoan, 8 CPUs, billed per hour)
E:\CODE\H_SAQMAODV\tvqmaodv-fanet ─push─► Letronghien/tvqmaodv-fanet ─pull─► ~/tvqmaodv-repo ──► ~/tvqmaodv-fanet/ns-3-tvqmaodv
   ▲                                                                              run → summarise → archive → POWER OFF
   └──────────── download ~/hsaqmaodv-<stage>.tgz into results/ ◄────────────┘
```

| Location | Path |
|---|---|
| Project folder (Windows) | `E:\CODE\H_SAQMAODV\tvqmaodv-fanet` |
| GitHub | `Letronghien/tvqmaodv-fanet` (private) |
| VM: clone (`git pull` only, never edited by hand) | `~/tvqmaodv-repo` |
| VM: isolated ns-3.48 tree | `~/tvqmaodv-fanet/ns-3-tvqmaodv` |
| VM: raw results | `~/tvqmaodv-fanet/results/<stage>/` |
| VM: archive to download | `~/hsaqmaodv-<stage>.tgz` (fixed name per stage) |

Earlier projects on the VM are not touched. This project uses the account `thayhiendaytoan@ns3-uav`.

## First time on the VM: read-only access to the private repository

The VM reads the repository through a deploy key (read-only, valid for this repository only):

```bash
ssh-keygen -t ed25519 -N "" -C "hsaqmaodv-vm" -f ~/.ssh/tvqmaodv_deploy
cat >> ~/.ssh/config <<'CFG'
Host github-tvqmaodv
    HostName github.com
    User git
    IdentityFile ~/.ssh/tvqmaodv_deploy
    IdentitiesOnly yes
CFG
cat ~/.ssh/tvqmaodv_deploy.pub   # GitHub: repository Settings > Deploy keys > Add deploy key (no write access)
git clone github-tvqmaodv:Letronghien/tvqmaodv-fanet.git ~/tvqmaodv-repo
```

## Each round

1. The code is written directly into the project folder and pushed from the VS Code terminal:
   ```powershell
   cd E:\CODE\H_SAQMAODV\tvqmaodv-fanet
   git add -A
   git commit -m "<message>"
   git push
   ```
2. On the VM (clone the first time, pull afterwards) every stage is a single command, started inside `tmux` so that a
   lost SSH connection does not stop it:
   ```bash
   cd ~/tvqmaodv-repo && git pull
   tmux new -s hsa
   bash ~/tvqmaodv-repo/tools/hsaqmaodv-stage.sh <check|arp|screen|screen2|screen3|screen4|screen5|dev|test>
   ```
   When the stage ends the script **summarises the runs, archives the results and powers the VM off** (two minutes
   later; cancel with `sudo shutdown -c`), also after an error; the log is part of the archive. `NO_POWEROFF=1`
   keeps the VM on.
3. The VM is started again and the archive is downloaded into `results\` of the project folder for analysis.

## Separation of the stages (no selection on test data)

| Stage | Seeds | Note |
|---|---|---|
| `check` | 901-902 | build, one run of every protocol, run time, Hello and ARP switches |
| `arp` | 801-805 | ARP DeadTimeout sweep on the baselines; written to `results/arp/selection_arp.json` |
| `screen`, `screen2`, `screen3`, `screen4`, `screen5` | 501-510 | screening of mechanisms (five rounds, paired) |
| `dev` | 601-610 | configuration selected among three declared candidates; written to `results/selection.json` |
| `test` | 701-730 | only after the design and `selection.json` are committed and tagged `design-frozen` |

The `test` stage refuses to run if HEAD is not tagged `design-frozen` or if the working tree has uncommitted changes.
Every archive records the repository commit, the command line and the wall time of each run.

Note: the GitHub repository (`tvqmaodv-fanet`), the VM clone (`~/tvqmaodv-repo`) and the VM work area
(`~/tvqmaodv-fanet/ns-3-tvqmaodv`) keep their original names; the code, the module and the archives use the protocol
name H-SAQMAODV (`hsaqmaodv`).
