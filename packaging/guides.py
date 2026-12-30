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
    warning = (
        "**Test build.** The launcher is in Russian. Family rendering is experimental. Frame rate varies by hardware and scene. NVIDIA and AMD frame generation are not included. Back up your saves before testing. Game or driver crashes are possible."
        if en else
        "**Тестовая версия.** Лаунчер на русском. Режим Family экспериментальный. Частота кадров зависит от оборудования и сцены. Генерация кадров NVIDIA и AMD в выпуск не входит. Перед проверкой сохраните копию прогресса. Возможны сбои игры и драйвера."
    )
    link = "Download installer + guides" if en else "Скачать установщик с инструкциями"
    links = (f"**[{link}]({download}-setup.zip)** · [{first}]({prefix}docs/INSTALL.{lang}.md) · "
             f"[{second}]({prefix}docs/CONTROLS.{lang}.md)")
    items = ["## " + language, intro, links, warning]
    if short:
        items.append(
            "Extract **setup.zip**, run the unsigned **MSI** and open **RCVR Native** from Start. Select your game, click **Установить адаптер** (Install adapter), connect the headset and click **Запустить в VR** (Launch in VR). Tap A to interact, X to scan or Y for the character menu. Hold Y for abilities."
            if en else
            "Распакуйте архив **setup.zip**, запустите **MSI** без цифровой подписи и откройте **RCVR Native** через меню «Пуск». Выберите игру, нажмите **«Установить адаптер»**, подключите шлем и нажмите **«Запустить в VR»**. A — действие, X — сканер, Y — меню персонажа. Удерживайте Y для выбора способности."
        )
    else:
        for kind, title in (("INSTALL", first), ("CONTROLS", second)):
            body = guides[f"{kind}.{lang}"].split("\n", 1)[1].strip().replace("\n## ", "\n#### ")
            items.extend(["### " + title, body])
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
