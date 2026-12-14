# HyperX Cloud Stinger 2 Manager

A small, free Windows app for the **HyperX Cloud Stinger 2 Wireless** headset. It shows the battery level next to the clock, without NGENUITY.

![The panel with a good battery, and with a low one](docs/panel.png)

- **Battery:** the percentage is always in the tray. The icon and the panel turn red at 25%, with no pop-ups.
- **Sound:** change the volume, the output and the microphone in one place.
- **Tests:** record yourself for 3 seconds and listen back, or check the left and right side. Recordings are never saved to a file.
- **Dark or light:** follows your Windows theme, or switch it yourself with the sun or moon button.
- **Lightweight:** one 0.15 MB program that uses about 6 MB of memory. No ads, no account, no internet access.

## Install

1. Download [**CloudStinger2Battery-Setup.exe**](https://github.com/danielboboc00/HyperX-Cloud-Stinger-2-Manager/releases/latest/download/CloudStinger2Battery-Setup.exe) and run it. It does not need administrator rights.
2. If Windows says it "protected your PC", click **More info**, then **Run anyway**. You see this because the installer is not signed.
3. Click the new icon next to the clock. If it is not there, click the small arrow and drag the icon onto the taskbar.

You need 64-bit Windows 10 or 11. So far it has only been tested on Windows 11. The app is called **Cloud Stinger 2 Battery** in the Start menu and in Windows Settings > Apps, where you can uninstall it.

Prefer not to install anything? `CloudStinger2Battery.exe` on the [releases page](https://github.com/danielboboc00/HyperX-Cloud-Stinger-2-Manager/releases/latest) runs on its own.

## Good to know

- Right-click the icon for the settings: when to turn red, how often to check, number or bar, dark or light, and starting with Windows.
- **Shows "Off" while the headset is on?** Switch the headset off and on again, or plug its USB dongle out and back in.
- **"No headset found"?** Try another USB port, preferably directly on the PC.
- **The microphone test hears nothing?** Check that the right microphone is selected and not muted, and that Windows Settings > Privacy > Microphone lets desktop apps use it.

Something else wrong? [Open an issue](https://github.com/danielboboc00/HyperX-Cloud-Stinger-2-Manager/issues).

## Build it yourself

On Ubuntu or WSL. The app and the installer end up in `build/`.

```sh
sudo apt install g++-mingw-w64-x86-64 nsis
./build.sh
```

## Thanks

A big thank you to [auto94](https://github.com/auto94) and everyone who contributed to [HyperX-Cloud-2-Battery-Monitor](https://github.com/auto94/HyperX-Cloud-2-Battery-Monitor). This app is written from scratch, but the commands that ask the headset for its battery level come from their work.

## License

Made by Daniel Boboc, free under the [MIT license](LICENSE.txt).

This is an unofficial project, not affiliated with or endorsed by HP or HyperX. Their names are used only to say which headset it works with.
