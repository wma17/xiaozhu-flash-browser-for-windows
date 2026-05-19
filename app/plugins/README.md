# Flash plugin drop-in folder

This folder is intentionally empty in source control.

For Windows builds, copy a Windows x64 PPAPI Flash DLL here as something like:

```text
pepflashplayer64_24_0_0_186.dll
```

Other `pepflashplayer*.dll` names are also detected. `Flash.ocx` is not a PPAPI plugin and will not work with Electron.

Then run:

```powershell
powershell -ExecutionPolicy Bypass -File scripts\build-speed-shim-windows.ps1
powershell -ExecutionPolicy Bypass -File scripts\build-windows.ps1
```

The build script copies the Flash DLL and the optional `PepperFlashPlayerSpeed.dll`
shim into the packaged `resources\app\plugins` folder.
