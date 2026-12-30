"""Use the four guides for the bilingual project page, release and Windows offline copies."""
from pathlib import Path
import argparse
import re
import shutil

root = Path(__file__).resolve().parents[1]
public = root / "packaging/public"
if not public.is_dir():
    public = root
repo = "https://github.com/ANUNNAK7/RoboCop-VR"
version = re.search(r"\$name = 'RCVR-Native-([\d.]+)'", (root / "tools/build_native.ps1").read_text(encoding="utf-8-sig"))[1]
tag = "v" + version
release = f"{repo}/releases/tag/{tag}"
download = f"{repo}/releases/download/{tag}/RCVR-Native-{version}"
base = f"{repo}/blob/{tag}/"
guides = {}
for lang in ("en", "ru"):
    for kind in ("INSTALL", "CONTROLS"):
        key = f"{kind}.{lang}"
        guides[key] = (root / f"docs/{key}.md").read_text(encoding="utf-8-sig").strip()
        if not guides[key].splitlines()[0].endswith(" " + version):
            raise SystemExit(f"Review guide for {tag}: {key}")


def section(lang, short):
    en = lang == "en"
    prefix = base if short else ""
    language = "English" if en else "Русский"
    first, second = ("Installation", "Quest controls") if en else ("Установка", "Управление Quest")
    intro = (
        "Step into Detroit in **RoboCop: Rogue City** and **Unfinished Business**. Draw the Auto-9 from your thigh, reload by hand and scan the scene. RCVR Native adds full-body VR, tracked hands, two-handed weapons, melee and throwable objects. Both games use one OpenXR launcher and run without UEVR."
        if en else
        "Посмотрите на Детройт глазами Робокопа в **RoboCop: Rogue City** и **Unfinished Business**. Достаньте Auto-9 из кобуры в бедре, смените магазин руками и включите сканер. В VR видны тело и руки, работают двуручный хват, ближний бой и броски предметов. Обе игры запускаются через один лаунчер OpenXR без UEVR."
    )
    changes = (
        "**Abilities now work with hand selection.** Hold **Y**, move your left hand over Dash, Shield, Shockwave or Slow Motion, then **release Y** on the highlighted name. A dot tracks your hand. Move back to the center and release to cancel. The game still checks unlocks and cooldowns.\n\n"
        "**Updated launcher.** English is the default on first launch. Switch between **EN** and **RU** at the top. The launcher remembers the language independently of your game and graphics settings."
        if en else
        "**Способности теперь срабатывают при выборе рукой.** Зажмите **Y**, наведите левую руку на рывок, щит, ударную волну или замедление времени и **отпустите Y** на подсвеченной надписи. Точка показывает положение руки. Для отмены верните руку в центр и отпустите Y. Игра учитывает доступность и перезарядку навыка.\n\n"
        "**Обновили лаунчер.** При первом запуске он открывается на английском. Переключатель **EN / RU** находится вверху окна. Выбор сохраняется отдельно от настроек игры и графики."
    )
    warning = (
        "**Test build.** Back up your saves before testing. Game or driver crashes are possible. Family rendering is experimental. NVIDIA and AMD frame generation are not included."
        if en else
        "**Тестовая версия.** Сделайте копию сохранений. Возможны сбои игры и драйвера. Режим Family экспериментальный. Генерация кадров NVIDIA и AMD в выпуск не входит."
    )
    link = "Download installer + guides" if en else "Скачать установщик с инструкциями"
    links = (f"**[{link}]({download}-setup.zip)** · [{first}]({prefix}docs/INSTALL.{lang}.md) · "
             f"[{second}]({prefix}docs/CONTROLS.{lang}.md)")
    items = ["## " + language]
    if not short:
        items.append(intro)
    items.extend([links, changes])
    if short:
        items.append(
            "**Install or update.** Close both games. If updating from 0.9.21 or earlier, remove the old adapter from each game first. Extract the setup ZIP and run just one unsigned MSI (EN or RU). Open RCVR Native, select your game, click **Install adapter**, connect your headset and select **Launch in VR**. Both language guides are included."
            if en else
            "**Установка и обновление.** Закройте обе игры. При обновлении с 0.9.21 или более ранней версии сначала снимите старые адаптеры. Распакуйте ZIP и запустите один из двух установщиков MSI без цифровой подписи (RU или EN). Откройте RCVR Native, нажмите **RU**, выберите игру и нажмите **«Установить адаптер»**. Подключите шлем и нажмите **«Запустить в VR»**. В архиве есть инструкции на обоих языках."
        )
    else:
        for kind, title in (("INSTALL", first), ("CONTROLS", second)):
            body = guides[f"{kind}.{lang}"].split("\n", 1)[1].strip().replace("\n## ", "\n#### ")
            items.extend(["### " + title, body])
    items.append(warning)
    return "\n\n".join(items)


def page(short):
    p = base if short else ""
    top = f"# RCVR Native {version} · RoboCop VR"
    nav = f"[English](#english) · [Русский](#русский) · [Releases]({release}) · [GPL-3.0-only]({p}LICENSE)"
    if short:
        top = f"**[Full guide · Полное руководство]({base}README.md)**"
        nav = f"[Source · Исходники]({download}-source.zip) · [GPL-3.0-only]({base}LICENSE)"
    footer = f"""## License · Лицензия

Unofficial mod. Games, game assets and saves are not included. Original RCVR code is licensed under [GNU GPL v3.0 only]({p}LICENSE). Third-party components retain their own licenses.

Неофициальная модификация. Игры, их ресурсы и сохранения в комплект не входят. Собственный код RCVR распространяется по [GNU GPL версии 3.0]({p}LICENSE). Сторонние компоненты сохраняют свои лицензии.

[Build · Сборка]({p}BUILD.md) · [Third-party notices · Сторонние компоненты]({p}THIRD_PARTY.md)"""
    return "\n\n".join([top, nav, section("en", short), "---", section("ru", short), footer]) + "\n"


def plain(text):
    lines = []
    for line in text.replace("**", "").splitlines():
        if line.startswith("|"):
            if line.startswith("|---"):
                continue
            line = "  —  ".join(c.strip() for c in line.strip("|").split("|"))
        lines.append(line.lstrip("# "))
    return "\n".join(lines) + "\n"


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--sync", action="store_true", help="Update the two GitHub pages")
    parser.add_argument("--payload", type=Path)
    args = parser.parse_args()
    for name in ("README.md", "RELEASE.md"):
        doc = public / name
        expected = page(name == "RELEASE.md")
        if args.sync:
            doc.write_text(expected, encoding="utf-8", newline="\n")
        if doc.read_text(encoding="utf-8") != expected:
            raise SystemExit("Run python packaging/guides.py --sync after editing guides")
    if args.payload:
        dst = args.payload
        shutil.copyfile(public / "LICENSE", dst / "LICENSE.txt")
        offline = {k: plain(v) for k, v in guides.items()}
        offline["SOURCE"] = (f"RCVR Native {version} · GPL-3.0-only\n"
                             f"Source code / Исходный код\n{download}-source.zip\n{repo}/tree/{tag}\n"
                             f"Third-party notices / Сторонние компоненты\n{base}THIRD_PARTY.md\n")
        for key, text in offline.items():
            (dst / (key + ".txt")).write_text(text, encoding="utf-8-sig", newline="\r\n")


if __name__ == "__main__":
    main()
