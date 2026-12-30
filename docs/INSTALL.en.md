# Installation · RCVR Native 0.9.22

**Requirements** — Windows 10/11 x64, a DirectX 12 GPU, a Steam copy of either game, SteamVR installed for its OpenXR loader, and a PC VR headset with an active D3D11-compatible OpenXR runtime. You can install either game on its own.

**Upgrading from 0.9.21 or earlier?** Close both games. Use the old launcher to remove each adapter with **Снять адаптер**. Close the launcher and follow the steps below. Installing the new launcher alone leaves the old in-game scripts in place.

1. Launch the game normally once, then close it. Back up your saves. Disable automatic UEVR injection for this game. Resolve any existing UE4SS or ReShade installation before adding the adapter.
2. Download **RCVR-Native-0.9.22-setup.zip** from GitHub Releases and compare its SHA-256 with **SHA256SUMS.txt**. Extract the ZIP. Run just one installer, **RCVR-Native-0.9.22-en-x64.msi** for English or **RCVR-Native-0.9.22-ru-x64.msi** for Russian. Both are unsigned and work offline.
3. Open **RCVR Native** from Start. The launcher starts in English. Use **EN / RU** at the top to switch languages. It remembers your choice. Select your game, click **Install adapter**, check the game folder and confirm. Repeat the adapter step for the second game if needed.
4. Connect your headset to the PC, for example via Virtual Desktop. Click **Refresh** if you connected after opening the launcher. Start with **Direct · Two cameras**, XR 100% and **Stable** shadows. Click **Launch in VR**.

**Removing the mod** — Close the game. Select each modded game in the launcher and click **Remove adapter**. Then uninstall RCVR Native in Windows Settings. The MSI only manages the launcher and its files. The adapter can load during a flat-screen launch until you remove it.
