# RCVR Native 0.9.22 · RoboCop VR

[English](#english) · [Русский](#русский) · [Releases](https://github.com/ANUNNAK7/RoboCop-VR/releases/tag/v0.9.22) · [GPL-3.0-only](LICENSE)

## English

Step into Detroit in **RoboCop: Rogue City** and **Unfinished Business**. Draw the Auto-9 from your thigh, reload by hand and scan the scene. RCVR Native adds full-body VR, tracked hands, two-handed weapons, melee and throwable objects. Both games use one OpenXR launcher and run without UEVR.

**[Download installer + guides](https://github.com/ANUNNAK7/RoboCop-VR/releases/download/v0.9.22/RCVR-Native-0.9.22-setup.zip)** · [Installation](docs/INSTALL.en.md) · [Quest controls](docs/CONTROLS.en.md)

**Abilities now work with hand selection.** Hold **Y**, move your left hand over Dash, Shield, Shockwave or Slow Motion, then **release Y** on the highlighted name. A dot tracks your hand. Move back to the center and release to cancel. The game still checks unlocks and cooldowns.

**Updated launcher.** English is the default on first launch. Switch between **EN** and **RU** at the top. The launcher remembers the language independently of your game and graphics settings.

### Installation

**Requirements** — Windows 10/11 x64, a DirectX 12 GPU, a Steam copy of either game, SteamVR installed for its OpenXR loader, and a PC VR headset with an active D3D11-compatible OpenXR runtime. You can install either game on its own.

**Upgrading from 0.9.21 or earlier?** Close both games. Use the old launcher to remove each adapter with **Снять адаптер**. Close the launcher and follow the steps below. Installing the new launcher alone leaves the old in-game scripts in place.

1. Launch the game normally once, then close it. Back up your saves. Disable automatic UEVR injection for this game. Resolve any existing UE4SS or ReShade installation before adding the adapter.
2. Download **RCVR-Native-0.9.22-setup.zip** from GitHub Releases and compare its SHA-256 with **SHA256SUMS.txt**. Extract the ZIP. Run just one installer, **RCVR-Native-0.9.22-en-x64.msi** for English or **RCVR-Native-0.9.22-ru-x64.msi** for Russian. Both are unsigned and work offline.
3. Open **RCVR Native** from Start. The launcher starts in English. Use **EN / RU** at the top to switch languages. It remembers your choice. Select your game, click **Install adapter**, check the game folder and confirm. Repeat the adapter step for the second game if needed.
4. Connect your headset to the PC, for example via Virtual Desktop. Click **Refresh** if you connected after opening the launcher. Start with **Direct · Two cameras**, XR 100% and **Stable** shadows. Click **Launch in VR**.

**Removing the mod** — Close the game. Select each modded game in the launcher and click **Remove adapter**. Then uninstall RCVR Native in Windows Settings. The MSI only manages the launcher and its files. The adapter can load during a flat-screen launch until you remove it.

### Quest controls

**Grip** is the side button under your middle finger. **Trigger** is under your index finger. After a pause, center both sticks and release the buttons, grips and triggers.

#### Movement and interaction

| Input | Action |
|---|---|
| Left stick | Move relative to your view. Click while moving to run. |
| Right stick | Turn left or right. Click for night vision. |
| Both stick clicks | Hold for 0.8 seconds to recenter. |
| Left Menu button | Tap to pause. Hold for 0.5 seconds for the map. |
| A | Interact or pick up loot. Hold when prompted. Face the center of a breachable door from about a meter away. For some panels and elevators, hold a free palm against the button. |
| A in dialogue or cutscenes | Use the stick and tap A to choose a reply. Hold A to skip when allowed. In a cutscene, start a fresh press and hold for about 1.3 seconds. |
| X | Tap to toggle the scanner. Hold for 0.4 seconds to heal. |
| Y | Tap for the character menu. Hold for a quarter of a second to choose an ability. |

**Abilities** — Hold Y and move your left palm. The dot shows where you are pointing. Move up for Dash, right for Shield, down for Shockwave or left for Slow Motion. When the label grows and changes color, **release Y** to activate it. Return your palm to the center and release to cancel. If you see «НЕДОСТУПНО» (Unavailable), check the skill unlock and cooldown.

#### Weapons and reloading

1. **Draw the Auto-9.** At your right thigh, press the right trigger, squeeze grip and pull the weapon away. Release the trigger before firing. To holster, bring it back to the thigh, press the trigger once and release grip.
2. **Fire and switch hands.** Hold the handle with grip and fire with that hand's trigger. Grip the fore-end or the base of the pistol with your other hand for support. To transfer, grip the handle with your free hand before releasing the first. To spin the Auto-9, hold it in the right hand alone, release both triggers and flick the right stick up or down.
3. **Secondary weapon.** If the slot is occupied, release both triggers and squeeze grip behind your right shoulder with your free right hand. To take a weapon from the floor, use A as prompted, then grip it within two seconds.
4. **Manual reload (default).** Release the trigger and press B to eject the magazine. Bring your free hand to the shoulder on the same side, hold its trigger, insert the magazine and release. Grip the slide or charging handle, pull it back and release.
5. **Pump shotgun.** Take shells one at a time from the shoulder and insert them underneath. Grip the pump, pull back and push forward.
6. **Button reload.** Pause, press Y, select **Перезарядка** (Reload) and press A to toggle **По кнопке B** (Reload with B). Repeat to restore manual reload.

#### Hands and close combat

- **Punch** — Away from the holster, squeeze grip and trigger on a free hand and swing.
- **Spike** — Make a right fist and flick the right stick up. Pull your hand back to withdraw the spike. Flick up again or open the fist to retract it.
- **Grab and throw** — Bring an open palm to a grabbable enemy or object, hold grip without the trigger, then release during the swing. A is reserved for other interactions.

#### Menus and Murphy

| Screen | Navigation |
|---|---|
| Main menu or pause | Left stick moves the pointer, right stick scrolls. A selects, B goes back, Y opens VR settings. |
| Character menu | Right stick or mouse moves the pointer, left stick scrolls. A selects, B goes back. Right trigger advances a tab, right grip goes back one tab. |

**Alex Murphy in Unfinished Business** — In chapter 4, squeeze right grip within two seconds when the SIG appears, or it will return to the belt. To draw it again, reach for the right side of the belt and squeeze grip with either hand. RoboCop's spike, scanner, abilities and shoulder weapon are unavailable in this mode.

**Test build.** Back up your saves before testing. Game or driver crashes are possible. Family rendering is experimental. NVIDIA and AMD frame generation are not included.

---

## Русский

Посмотрите на Детройт глазами Робокопа в **RoboCop: Rogue City** и **Unfinished Business**. Достаньте Auto-9 из кобуры в бедре, смените магазин руками и включите сканер. В VR видны тело и руки, работают двуручный хват, ближний бой и броски предметов. Обе игры запускаются через один лаунчер OpenXR без UEVR.

**[Скачать установщик с инструкциями](https://github.com/ANUNNAK7/RoboCop-VR/releases/download/v0.9.22/RCVR-Native-0.9.22-setup.zip)** · [Установка](docs/INSTALL.ru.md) · [Управление Quest](docs/CONTROLS.ru.md)

**Способности теперь срабатывают при выборе рукой.** Зажмите **Y**, наведите левую руку на рывок, щит, ударную волну или замедление времени и **отпустите Y** на подсвеченной надписи. Точка показывает положение руки. Для отмены верните руку в центр и отпустите Y. Игра учитывает доступность и перезарядку навыка.

**Обновили лаунчер.** При первом запуске он открывается на английском. Переключатель **EN / RU** находится вверху окна. Выбор сохраняется отдельно от настроек игры и графики.

### Установка

**Что понадобится** — Windows 10/11 x64, видеокарта с DirectX 12, Steam-версия хотя бы одной игры, установленный SteamVR для загрузчика OpenXR и шлем для ПК с активной средой OpenXR, поддерживающей D3D11. Можно установить только одну из игр.

**Обновляетесь с 0.9.21 или более ранней версии?** Закройте обе игры. В старом лаунчере по очереди выберите каждую игру с модом и нажмите **«Снять адаптер»**. Закройте лаунчер и выполните шаги ниже. Установка одного только лаунчера оставит в игре старые скрипты.

1. Один раз запустите игру обычным способом и закройте её. Сделайте копию сохранений. Отключите автоинжектор UEVR для этой игры. Перед установкой адаптера проверьте, нет ли конфликта с уже установленными UE4SS или ReShade.
2. Скачайте **RCVR-Native-0.9.22-setup.zip** из раздела Releases на GitHub, сверьте SHA-256 архива с **SHA256SUMS.txt** и распакуйте его. Запустите только один установщик. Для русского языка выберите **RCVR-Native-0.9.22-ru-x64.msi**, для английского — **RCVR-Native-0.9.22-en-x64.msi**. Оба работают без сети и не имеют цифровой подписи.
3. Откройте **RCVR Native** через меню «Пуск». При первом запуске лаунчер откроется на английском. Нажмите **RU** вверху окна. Лаунчер запомнит выбор. Выберите игру, нажмите **«Установить адаптер»**, проверьте папку игры и подтвердите установку. Для второй игры повторите установку адаптера.
4. Подключите шлем к ПК, например через Virtual Desktop. Если лаунчер уже открыт, нажмите **«Обновить»**. Для начала выберите **«Direct · две камеры»**, XR 100% и стабильные тени. Нажмите **«Запустить в VR»**.

**Удаление мода** — Закройте игру. В лаунчере по очереди выберите каждую игру с модом и нажмите **«Снять адаптер»**. Затем удалите RCVR Native через параметры Windows. MSI управляет только лаунчером и его файлами. Пока адаптер установлен, он может загружаться и при обычном запуске игры.

### Управление Quest

**Хват** — боковая кнопка под средним пальцем. **Курок** — под указательным. После паузы верните стики в центр и отпустите кнопки, хваты и курки.

#### Движение и взаимодействие

| Кнопка | Действие |
|---|---|
| Левый стик | Ходьба относительно взгляда. Нажмите на ходу для бега. |
| Правый стик | Поворот влево и вправо. Нажмите для ночного видения. |
| Оба стика | Удерживайте нажатыми 0,8 секунды для возврата в центр. |
| Меню слева | Коротко нажмите для паузы. Удерживайте 0,5 секунды для карты. |
| A | Действие или подбор. Удерживайте по подсказке. Чтобы выбить дверь, встаньте напротив её центра примерно в метре от неё. К некоторым кнопкам лифта и панелей можно приложить свободную ладонь до срабатывания. |
| A в диалоге или ролике | Выберите ответ стиком и нажмите A. Для пропуска удерживайте A, если игра позволяет. В ролике нажмите заново и держите около 1,3 секунды. |
| X | Короткое нажатие переключает сканер. Удерживайте 0,4 секунды для лечения. |
| Y | Коротко нажмите для меню персонажа. Удерживайте четверть секунды для выбора способности. |

**Способности** — Удерживайте Y и двигайте левую ладонь. Точка показывает, куда вы наводитесь. Сверху — рывок, справа — щит, снизу — ударная волна, слева — замедление времени. Когда надпись увеличится и сменит цвет, **отпустите Y**. Для отмены верните ладонь в центр и отпустите Y. Если появилось «Недоступно», проверьте, открыт ли навык и закончилась ли его перезарядка.

#### Оружие и перезарядка

1. **Auto-9 из кобуры.** У правого бедра нажмите правый курок, сожмите хват и отведите руку. Перед стрельбой отпустите курок. Чтобы убрать пистолет, поднесите его к бедру, нажмите курок один раз и отпустите хват.
2. **Стрельба и смена рук.** Удерживайте рукоятку хватом и стреляйте курком этой руки. Второй рукой возьмитесь за цевьё или поддержите пистолет снизу у магазина. Для передачи возьмитесь свободной рукой за рукоятку и только потом отпустите первую. Для вращения Auto-9 держите его одной правой рукой, отпустите оба курка и качните правый стик вверх или вниз.
3. **Второе оружие.** Если слот занят, отпустите оба курка, заведите свободную правую руку за правое плечо и сожмите хват. Для подбора оружия с пола используйте A по подсказке и в течение двух секунд зажмите хват.
4. **Ручная перезарядка по умолчанию.** Отпустите курок и нажмите B для сброса магазина. Поднесите свободную руку к плечу с той же стороны, зажмите её курок, вставьте магазин и отпустите курок. Хватом оттяните затвор или рукоятку взведения и отпустите.
5. **Помповый дробовик.** Берите патроны у плеча по одному и вставляйте снизу. Зажмите хват на цевье, потяните назад и верните вперёд.
6. **Перезарядка кнопкой.** На паузе нажмите Y, выберите строку **«Перезарядка»** и нажмите A для режима **«По кнопке B»**. Повторите для возврата к ручной перезарядке.

#### Руки и ближний бой

- **Удар** — Вдали от кобуры зажмите хват и курок свободной руки и нанесите удар.
- **Штырь** — Сожмите правый кулак и отклоните правый стик вверх. Чтобы вытащить штырь, потяните руку назад. Чтобы убрать его, снова отклоните стик вверх или разожмите кулак.
- **Захват и бросок** — Поднесите ладонь к доступному для захвата противнику или предмету, зажмите хват без курка и отпустите на взмахе. Кнопка A для захвата не нужна.

#### Меню и режим Мёрфи

| Экран | Навигация |
|---|---|
| Главное меню или пауза | Левый стик двигает курсор, правый прокручивает список. A выбирает, B возвращает назад, Y открывает настройки VR. |
| Меню персонажа | Правый стик или мышь двигает курсор, левый стик прокручивает список. A выбирает, B возвращает назад. Правый курок открывает следующую вкладку, правый хват — предыдущую. |

**Алекс Мёрфи в Unfinished Business** — В четвёртой главе сожмите правый хват в течение двух секунд после появления SIG, иначе пистолет опустится в кобуру. Чтобы достать его снова, поднесите любую руку к кобуре справа на поясе и сожмите хват. Штырь, сканер, способности Робокопа и оружие за плечом в этом режиме недоступны.

**Тестовая версия.** Сделайте копию сохранений. Возможны сбои игры и драйвера. Режим Family экспериментальный. Генерация кадров NVIDIA и AMD в выпуск не входит.

## License · Лицензия

Unofficial mod. Games, game assets and saves are not included. Original RCVR code is licensed under [GNU GPL v3.0 only](LICENSE). Third-party components retain their own licenses.

Неофициальная модификация. Игры, их ресурсы и сохранения в комплект не входят. Собственный код RCVR распространяется по [GNU GPL версии 3.0](LICENSE). Сторонние компоненты сохраняют свои лицензии.

[Build · Сборка](BUILD.md) · [Third-party notices · Сторонние компоненты](THIRD_PARTY.md)
