# Windows host integration

Every Windows GUI build in this repository must compile and use
`host/window/monitor_select.cpp` and `.h` for startup monitor placement.
Do not select monitors by enumeration order. Use stable device ID first,
configured monitor number second, OS primary as the fallback. Preserve this
integration when replacing the frontend.
