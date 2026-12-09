# arqlab

arqlab shows the lab's machines and how busy each core is. It also queues jobs onto them, so two sessions don't time things on the same cores. It's one Python file with no dependencies beyond the standard library, plus `hosts.json`.

```
arqlab start                 # the daemon, as a systemd user service; page at http://127.0.0.1:8765
arqlab hosts                 # x86-64 and arm64 machines: online, model, core kinds, use, load, held cores
arqlab top -w -p 3           # per-core use, refreshed every 5 s, with the 3 busiest processes per machine
arqlab ps nova               # busiest processes there: % CPU, core, affinity, command line
arqlab df [HOST..]           # every real filesystem: % used, GB free of total, mount, device; and disk traffic
arqlab top -w -s             # core use plus storage, every 5 s
```

## Jobs

arqlab is the one place jobs are submitted, from the command line below or from the page's **Submit a job** form. The form takes where, cores, core kind, exact cores, timeout, memory cap, owner, working directory and command, with checkboxes for exclusive, any-load and HOME=/nonexistent. The page's job table has **log** and **cancel/release** buttons and shows what each owner has running and queued.

```
arqlab submit --arch arm64 -c 2 --class big --put ./ndsrun --fetch '*.txt' -w -- ./ndsrun bios-ds x.nds
arqlab submit --host nova --cpus 3-6 -x -t 30m -n "release timing" -- ./bench.sh
arqlab submit --host desktop --mem 2G -- make -j2          # runs in the current directory
arqlab jobs          # queued, running, finished in the last hour (waiting ones say why)
arqlab log -f 12     # follow the output
arqlab wait 12       # wait; prints the output; exits with the job's code
arqlab show 12       # details, and where the results were brought back to
arqlab cancel 12     # kill it (whole process group)
```

- **Where it runs.** `--host NAME`, or `--arch x86|arm64` for any machine of that kind. `ask_first` machines only take jobs given with `--host` (none at present). The halftop is open to every session for non-CD systems.
- **Which cores.** `-c N` picks the quietest N cores of the fastest kind that fits. It uses one hardware thread per physical core, and skips cores that are over 50% busy with anything else. `--class little|big|prime|fast` restricts the kind of core. `--cpus 3-6` names the cores exactly. `--any-load` skips the wait for busy cores to calm down.
- **Timing runs: `-x`.** The job waits until nothing else of arqlab's runs on that machine. It then waits for its own cores to fall under 20% use. Nothing else of arqlab's starts there until it ends. Other jobs queued for that machine wait behind it.
- **Files.** `--put PATH` copies files or folders into the job's directory first. That directory is the working directory unless `-d DIR` says otherwise. On the desktop, the default working directory is the current one. `--fetch GLOB` brings files back after the run. The copy runs on its own while the job's cores are held, so a large `--put` to a slow machine doesn't hold up other jobs; a job cancelled during its copy never starts. Results go to `~/.local/share/arqlab/jobs/ID/`, with `out` holding the output. arqlab keeps its own `.arqlab-run.sh`, `out`, `pid`, `rc`, `rc.tmp` and `start` in the job folder, and refuses a `--put` file with one of those names.
- **Limits.** `-t 30m` kills the job after that long. `--mem 2G` caps memory with no swap. On the desktop the default cap is 2G. On ROCKNIX the cap works through systemd-run. Batocera has no memory cap, and the job's note says so. `--nice`, `--priority`.
- **Other options.** `--env K=V` sets an environment variable. Cores are best run with `--env HOME=/nonexistent`. `--owner` defaults to `$ARQLAB_OWNER` or the repository's name. Set `ARQLAB_OWNER` per session so `arqlab jobs` shows who is who.
- **Holding cores.** `arqlab hold nova --cpus 3-6 --for 2h --why "arqNDS timing"` holds cores without running anything. `cancel` releases them. While held, arqlab places nothing on those cores.
- **Turning a machine off for jobs.** `arqlab disable rp5` keeps new jobs off a machine. `arqlab enable rp5` lets them back on.

## How it works

- **Watching.** The daemon starts a small Python agent on each machine over one ssh connection: `python3 -`, with the code sent on stdin and nothing installed. The desktop runs the same agent locally. Every 5 seconds the agent prints the per-core counters from `/proc/stat`, load, memory and clocks. It also prints the processes that used the most CPU in that window, with their last core and their affinity. On machines with a battery (the handhelds, the halftop), it adds each battery's charge, whether it is charging, and the power going in or out (current times voltage, since some drivers' power_now is wrong). `arqlab hosts`, `arqlab top` and the page show it, in red under 20% when not charging.
- **Machine details.** The kinds of core come from each core's top clock, so little, big and prime on the Snapdragon handhelds. Physical cores come from sysfs topology.
- **Remote jobs.** A remote job runs from `JOBDIR/ID/.arqlab-run.sh` under `setsid nohup`, as `taskset -c CORES nice -n N sh -c CMD`. It writes `pid`, `out` and finally `rc` in that directory.
- **Desktop jobs.** A desktop job is its own systemd user service, `arqlab-job-ID`, with the memory cap on it.
- **Restarts and lost jobs.** The daemon checks the `rc` and `pid` files every 2 seconds, so it picks running jobs back up after a restart. A job whose process vanished without an `rc` is marked `lost`.
- **State.** State is kept in `~/.local/share/arqlab/`: `jobs.db` (sqlite), results, and the ssh control sockets. The API is plain JSON on 127.0.0.1:8765: `GET /api/state`, `GET /api/job?id=`, `POST /api/submit`, `/api/cancel`, `/api/enable`.

## Machines

Copy `hosts.example.json` to `hosts.json` (kept out of git: it holds your own addresses), then edit it to add, change or remove machines:

| Field | What it does |
|---|---|
| `addr` | Where the machine is; `local` for the desktop |
| `jobdir` | Where jobs run on the machine |
| `cpus` | Cores jobs may use |
| `max_cores` | Most cores jobs may hold there at once |
| `max_job_cores` | Most cores one job may take there: a job given `--host` that asks for more is refused, and one given `--arch` goes elsewhere (the mini PC: 8) |
| `mem` | Default memory cap for jobs there |
| `ask_first` | Jobs go there only with `--host` |
| `note` | Free text |

Restart the daemon after editing: `arqlab stop; arqlab start`.

`arqlab discover` scans the local /24 networks for open ssh. It names what it finds, with the architecture and core count where the key works, and marks machines not yet in `hosts.json`. It doesn't add anything itself.

Every machine uses root with `~/.ssh/rocknix_dev`. arqlab never reboots a machine and never touches processes it didn't start.
