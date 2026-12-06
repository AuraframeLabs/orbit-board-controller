# Contributing

Orbit Board welcomes changes to the Windows VST3, the Brick controller, and the documentation. Fork the repository, make your changes on a branch, and open a pull request. Open an issue first if you want to discuss a new effect or a larger change.

## Windows VST3

Start with the [plugin source and build guide](source/README.md). Presets, LFO behavior, effect modules, workflow fixes, and UI improvements are welcome.

- Tell us which preset or module changed and how you tested it. Include the plugin build, DAW version, tempo, and preset where relevant.
- For a DSP or preset change, describe what you hear. Check that preset changes land where intended and that randomized changes preserve the intended pitch. A short before-and-after clip using audio you can share is helpful.
- If you touch project state or plugin parameters, check that an existing session opens and recall still works. Call out any compatibility changes in your pull request.

## TrimUI Brick Pro controller

Themes, button maps, handheld ports, and controller usability fixes are welcome. For a bug, include your device model, firmware version, controller build, and what happened. Please remove local IP addresses and pairing codes from screenshots and logs.

Before opening a pull request, build the controller and check the settings screen, stick movement, button releases, and reconnect behavior. For changes to the shared packet format, describe which released VST3 versions can still pair with the controller.

## Licensing

The [plugin uses GNU AGPLv3](source/README.md#license). The controller and its shared headers are available under the [MIT License](LICENSE). See the source guide for the scope of each license.
