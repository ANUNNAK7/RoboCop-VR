# Third-party components · Сторонние компоненты

Original RCVR code is licensed under [GPL-3.0-only](LICENSE). The following third-party components keep their own terms. The installer bundles the original UE4SS and ReShade packages. OpenXR and FidelityFX headers are provided for development. The game, headset runtime and graphics drivers are separate.

Собственный код RCVR распространяется по [GPL-3.0-only](LICENSE). Сторонние компоненты сохраняют свои условия.

| Компонент | Назначение | Условия |
|---|---|---|
| [UE4SS 4.0.0](https://github.com/UE4SS-RE/RE-UE4SS/releases/tag/v4.0.0) | Загрузка модулей Lua. Официальный ZIP включён в MSI | [Текст лицензии](packaging/licenses/UE4SS.txt) |
| [ReShade 6.9.1](https://github.com/crosire/reshade/tree/v6.9.1) | Заголовки для сборки и оригинальный пакет ReShade с поддержкой дополнений. Лаунчер извлекает 64-битный модуль локально | [Условия](packaging/licenses/ReShade.txt) |
| [OpenXR SDK 1.1.41](https://github.com/KhronosGroup/OpenXR-SDK/tree/release-1.1.41) | Заголовки Khronos. Загрузчик используется из установленного SteamVR | [Условия](native/vendor/openxr/LICENSE) |
| [AMD FidelityFX SDK](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK) | Заголовки API для сборки. Драйверы и библиотека генерации кадров не распространяются | [Условия](packaging/licenses/FidelityFX.txt) |

В установленном комплекте тексты лицензий лежат рядом с RCVR.exe в файлах LICENSE-*.txt. При сборке MSI применяется [WiX Toolset](https://github.com/wixtoolset/wix3/releases/tag/wix3141rtm).
