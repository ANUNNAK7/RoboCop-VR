# Installation · RCVR Native 0.9.21

**Requirements** — Windows 10/11 x64, a DirectX 12 GPU, a Steam copy of either game, SteamVR installed for its OpenXR loader, and a PC VR headset with an active D3D11-compatible OpenXR runtime. You can install either game on its own. The installer and launcher use Russian labels.

1. Launch the game normally once, then close it. Back up your saves. Disable automatic UEVR injection for this game. Resolve any existing UE4SS or ReShade installation before adding the adapter.
2. Download **RCVR-Native-0.9.21-setup.zip** from GitHub Releases. The MSI is unsigned. Compare the ZIP's SHA-256 with **SHA256SUMS.txt**. Extract the ZIP and run **RCVR-Native-0.9.21-x64.msi**. The installer works offline.
3. Open **RCVR Native** from Start. Select your game, click **Установить адаптер** (Install adapter), check the game folder and confirm. Repeat this step for the other game if needed.
4. Connect your headset to the PC, for example via Virtual Desktop. Click **Обновить** (Refresh) if you connected after opening the launcher. Start with **Direct · две камеры** (two cameras), XR 100% and stable shadows. Click **Запустить в VR** (Launch in VR).

**Updating or removing** — Close the game. In the current launcher, select each modded game and click **Снять адаптер** (Remove adapter). Then install the update and repeat steps 3–4, or uninstall RCVR Native in Windows Settings. The MSI only manages the launcher and its files. The adapter can load during a flat-screen launch until you remove it.
