# Local runtime drop-ins

Put local-only binary dependencies here if you do not want them inside `app/plugins`.

For Windows Flash testing/builds, the build script will look for:

```text
vendor\pepflashplayer*.dll
```

These DLLs are intentionally ignored by Git. If you make a public release, only include a Flash DLL when you are sure you have redistribution rights.
