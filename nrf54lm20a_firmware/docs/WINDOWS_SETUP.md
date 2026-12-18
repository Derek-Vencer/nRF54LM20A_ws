# Windows 11 setup (Phase 1)

## 1. Install prerequisites

Use Windows PowerShell (not WSL) for these instructions. Git and GitHub CLI may already be installed; check `git --version` and `gh --version`. If missing, install them from their official sites or Windows Package Manager:

```powershell
winget install --id Git.Git -e
winget install --id GitHub.cli -e
```

Reopen PowerShell after installation. Get nRF Util from Nordic (Windows x64 example):

```powershell
$tools = "$env:USERPROFILE\nrf-tools"
New-Item -ItemType Directory -Force $tools | Out-Null
Invoke-WebRequest -Uri 'https://files.nordicsemi.com/artifactory/swtools/external/nrfutil/executables/x86_64-pc-windows-msvc/nrfutil.exe' -OutFile "$tools\nrfutil.exe"
$env:Path = "$tools;$env:Path"
nrfutil --version
nrfutil install sdk-manager
nrfutil sdk-manager search
nrfutil sdk-manager toolchain install --ncs-version v3.4.3
```

The PATH change above applies only to the current PowerShell session. Add the tools folder to your user PATH if desired. This procedure installs the toolchain only; `west update` obtains SDK source later. Use matching SDK/toolchain revisions. If the desired version is absent, stop and check the SDK manager output rather than silently selecting another version.

## 2. Create the private GitHub repository (first setup only)

Extract the starter ZIP into `C:\Project\nrf54lm20a_ws` so the repository folder is `C:\Project\nrf54lm20a_ws\nrf54lm20a_firmware`. The containing workspace should not already be another west workspace. Do not initialize the workspace root as a Git repository.

```powershell
Set-Location C:\Project\nrf54lm20a_ws\nrf54lm20a_firmware
gh auth status
# If not logged in, run: gh auth login
gh auth setup-git
git init -b main
git add .
git commit -m "v0.1.0: initialize nRF54LM20A SDK workspace and DK smoke tests"
gh repo create nrf54lm20a_firmware --private --source . --remote origin --push
```

Check the active GitHub account and Git author before committing. If the repository already exists, stop and inspect it instead of forcing or overwriting anything. Ensure the new repository is included in the ChatGPT GitHub app access list if remote editing is desired. Keep the repository private; do not upload internal schematics or restricted vendor files without authorization.

## 3. Initialize the west workspace and fetch SDK source

From the same PowerShell session, open a CMD shell in the installed Nordic toolchain environment:

```powershell
nrfutil sdk-manager toolchain launch --ncs-version v3.4.3 -- cmd.exe
```

In the resulting Command Prompt (CMD):

```bat
cd /d C:\Project\nrf54lm20a_ws
west --version
west init -l nrf54lm20a_firmware
west update
west topdir
west list nrf zephyr
git -C nrf describe --tags --exact-match
git -C nrf rev-parse HEAD
```

`west init` is a one-time operation. Do not rerun it in an initialized workspace. `west update` can be rerun to finish an interrupted download. If the SDK later reports a missing binary blob, follow its documented `west blobs fetch` instructions for the relevant module.

## 4. Compile (no flashing)

In the same toolchain CMD window:

```bat
cd /d C:\Project\nrf54lm20a_ws\nrf54lm20a_firmware
scripts\build_dk.cmd all
```

Or build individually:

```bat
west build -p always --no-sysbuild -b nrf54lm20dk/nrf54lm20a/cpuapp -d build/keyboard apps/keyboard
west build -p always --no-sysbuild -b nrf54lm20dk/nrf54lm20a/cpuapp -d build/dongle apps/dongle
```

The output is a single-image DK smoke test (no bootloader). Do not use it on the nRF54LM20A PCB. For an official nRF54LM20A DK only, after confirming the attached target, the matching silicon revision and that replacing its current firmware is acceptable, the usual command is `west flash -d build/keyboard` with a configured J-Link environment. Custom PCBA flashing is out of scope until GPIO, power, clock, and memory settings are reviewed.

## 5. Subsequent checkouts

On a second PC, install matching toolchain, create a fresh workspace and clone the private manifest repository as `nrf54lm20a_firmware`. Run `west init -l nrf54lm20a_firmware` and `west update` as above. For an existing workspace, reopen the toolchain environment, `git pull --ff-only` within the application repo, and run `west update` if dependencies changed.
