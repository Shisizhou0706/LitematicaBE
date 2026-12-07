# Isolated BDS smoke / fixture regression

From the LitematicaBE repository root, run in Windows PowerShell 5.1.

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File tools/isolated/run.ps1
```

Pass `-Fixture <file.litematic> -CommandsFile <UTF-8 script>` for fixture rounds; one BDS command per line, `# wait <seconds>` for asynchronous operations, and do not include `stop`. `-PluginDll` selects an archived plugin binary and `-StateFamilies` selects explicit family data; otherwise the release DLL and packaged data are used. `-SeedPacks` extracts the local build's embedded projection archive into the fresh world and writes the pack activation lists before BDS starts. Run in sequence on the default ports (UDP 29142/29143) or provide a dedicated unused `-Port`/`-PortV6` pair. Some current BDS configurations use a dual-stack listener on the IPv4-configured port.

Use `-SourceRoot` to select the BDS runtime. With the standard workspace layout, the runner picks up the sibling `LLBDS-26.60` directory.

Each invocation stages independent plain copies under `-RunsRoot` (default: `D:/LitematicaBE-isolated-roundtrip`). Overrides must also be on D:. The runner refuses to copy the runtime with less than 10 GiB free. After a verified graceful exit it removes only the replaceable runtime copies from that run, retaining the isolated world, console logs, inputs and exported schematics. Failed runs retain their files for diagnosis. The server upload service is disabled. Production worlds, packs, config files and processes are not written. Do not attach to the production console or use the production launcher. Only the runner's process handle is eligible for shutdown/timeout cleanup.

See `run-inputs.json` for input hashes and exact commands, `console.log` for sent commands and redirected stdout, `logs/latest.log` for LeviLamina/BDS output, and `run-result.json` for readiness, console checks, shutdown and exit code. Command-specific fixture acceptance is separate from runner smoke: verify success and exported artifacts; a graceful server exit alone does not prove placement/export.
