# RCVR Native 0.9.21 · RoboCop VR

[English](#english) · [Русский](#русский) · [Releases](https://github.com/ANUNNAK7/RoboCop-VR/releases/tag/v0.9.21) · [GPL-3.0-only](LICENSE)

## English

Step into Detroit in **RoboCop: Rogue City** and **Unfinished Business**. Draw the Auto-9 from your thigh, reload by hand and scan the scene. RCVR Native adds full-body VR, tracked hands, two-handed weapons, melee and throwable objects. Both games use one OpenXR launcher and run without UEVR.

**[Download installer + guides](https://github.com/ANUNNAK7/RoboCop-VR/releases/download/v0.9.21/RCVR-Native-0.9.21-setup.zip)** · [Installation](docs/INSTALL.en.md) · [Quest controls](docs/CONTROLS.en.md)

**Test build.** The launcher is in Russian. Family rendering is experimental. Frame rate varies by hardware and scene. NVIDIA and AMD frame generation are not included. Back up your saves before testing. Game or driver crashes are possible.

### Installation

**Requirements** — Windows 10/11 x64, a DirectX 12 GPU, a Steam copy of either game, SteamVR installed for its OpenXR loader, and a PC VR headset with an active D3D11-compatible OpenXR runtime. You can install either game on its own. The installer and launcher use Russian labels.

1. Launch the game normally once, then close it. Back up your saves. Disable automatic UEVR injection for this game. Resolve any existing UE4SS or ReShade installation before adding the adapter.
2. Download **RCVR-Native-0.9.21-setup.zip** from GitHub Releases. The MSI is unsigned. Compare the ZIP's SHA-256 with **SHA256SUMS.txt**. Extract the ZIP and run **RCVR-Native-0.9.21-x64.msi**. The installer works offline.
3. Open **RCVR Native** from Start. Select your game, click **Установить адаптер** (Install adapter), check the game folder and confirm. Repeat this step for the other game if needed.
4. Connect your headset to the PC, for example via Virtual Desktop. Click **Обновить** (Refresh) if you connected after opening the launcher. Start with **Direct · две камеры** (two cameras), XR 100% and stable shadows. Click **Запустить в VR** (Launch in VR).

**Updating or removing** — Close the game. In the current launcher, select each modded game and click **Снять адаптер** (Remove adapter). Then install the update and repeat steps 3–4, or uninstall RCVR Native in Windows Settings. The MSI only manages the launcher and its files. The adapter can load during a flat-screen launch until you remove it.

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

**Abilities** — Keep Y held and move your left palm up for Dash, right for Shield, down for Shockwave or left for Slow Motion. Release Y on the highlighted option to activate it. Return your palm to the center and release to cancel. The game controls which abilities are available.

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

---

## Русский

Посмотрите на Детройт глазами Робокопа в **RoboCop: Rogue City** и **Unfinished Business**. Достаньте Auto-9 из кобуры в бедре, смените магазин руками и включите сканер. В VR видны тело и руки, работают двуручный хват, ближний бой и броски предметов. Обе игры запускаются через один лаунчер OpenXR без UEVR.

**[Скачать установщик с инструкциями](https://github.com/ANUNNAK7/RoboCop-VR/releases/download/v0.9.21/RCVR-Native-0.9.21-setup.zip)** · [Установка](docs/INSTALL.ru.md) · [Управление Quest](docs/CONTROLS.ru.md)

**Тестовая версия.** Лаунчер на русском. Режим Family экспериментальный. Частота кадров зависит от оборудования и сцены. Генерация кадров NVIDIA и AMD в выпуск не входит. Перед проверкой сохраните копию прогресса. Возможны сбои игры и драйвера.

### Установка

**Что понадобится** — Windows 10/11 x64, видеокарта с DirectX 12, Steam-версия хотя бы одной игры, установленный SteamVR для загрузчика OpenXR и шлем для ПК с активной средой OpenXR, поддерживающей D3D11. Можно установить только одну из игр. Интерфейс установщика и лаунчера на русском.

1. Один раз запустите игру обычным способом и закройте её. Сделайте копию сохранений. Отключите автоинжектор UEVR для этой игры. Перед установкой адаптера проверьте, нет ли конфликта с уже установленными UE4SS или ReShade.
2. Скачайте **RCVR-Native-0.9.21-setup.zip** из раздела Releases на GitHub. У MSI нет цифровой подписи. Сверьте SHA-256 архива с **SHA256SUMS.txt**. Распакуйте архив и запустите **RCVR-Native-0.9.21-x64.msi**. Установщик работает без сети.
3. Откройте **RCVR Native** через меню «Пуск». Выберите игру, нажмите **«Установить адаптер»**, проверьте папку игры и подтвердите установку. Для второй игры повторите этот шаг отдельно.
4. Подключите шлем к ПК, например через Virtual Desktop. Если лаунчер уже открыт, нажмите **«Обновить»**. Для начала выберите **«Direct · две камеры»**, XR 100% и стабильные тени. Нажмите **«Запустить в VR»**.

**Обновление и удаление** — Закройте игру. В текущем лаунчере по очереди выберите каждую игру с модом и нажмите **«Снять адаптер»**. Затем установите обновление и повторите шаги 3–4 или удалите RCVR Native через параметры Windows. MSI управляет только лаунчером и его файлами. Пока адаптер установлен, он может загружаться и при обычном запуске игры.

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

**Способности** — Удерживая Y, переместите левую ладонь вверх для рывка, вправо для щита, вниз для ударной волны или влево для замедления времени. Отпустите Y на выделенном пункте. Для отмены верните ладонь в центр и отпустите Y. Доступность способностей определяет игра.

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

## License · Лицензия

Unofficial mod. Games, game assets and saves are not included. Original RCVR code is licensed under [GNU GPL v3.0 only](LICENSE). Third-party components retain their own licenses.

Неофициальная модификация. Игры, их ресурсы и сохранения в комплект не входят. Собственный код RCVR распространяется по [GNU GPL версии 3.0](LICENSE). Сторонние компоненты сохраняют свои лицензии.

[Build · Сборка](BUILD.md) · [Third-party notices · Сторонние компоненты](THIRD_PARTY.md)
