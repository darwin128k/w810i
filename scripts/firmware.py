"""firmware.py — варианты прошивки W810 R4EA031 с патчами .vkp.

  list                      варианты и их патчи
  new ИМЯ [ОТ_КОГО]         новый вариант (по умолчанию копия native)
  add ИМЯ ПАТЧ.vkp ...      поставить патчи
  remove ИМЯ ПАТЧ.vkp ...   снять патчи
  check ПАТЧ.vkp ...        подходит ли патч к native (ничего не пишет)
  flash ИМЯ ДАМП|-          взять сохранённую NOR (ФС, настройки); «-» — заводская

Вариант — это список патчей, образ каждый раз собирается заново из .mbn, поэтому
откат точный. native менять нельзя, исходные .mbn только читаются. Старые байты
каждого патча сверяются; не совпали — вариант остаётся прежним.
Исходники — firmware/ в корне проекта. Готовое лежит в рабочей папке (переменная
W810_WORK, по умолчанию /root/w810/work): firmware/ИМЯ и профиль input/fw-ИМЯ.json.
MAIN и FS — одной версии; код MAIN RED49 и RED50 побайтно одинаков.
"""
import json, os, re, shutil, sys
from pathlib import Path

sys.dont_write_bytecode = True
from mbn import chunks, records

repo = Path(__file__).resolve().parents[1]
work = Path(os.environ.get("W810_WORK", "/root/w810/work"))
store, NOR, GDFS = work / "firmware", 0x44000000, 0x47E00000
MAIN = repo / "firmware/W810_R4EA031_MAIN_GENERIC_HN_RED50.mbn"
FS = repo / "firmware/W810_R4EA031_FS_EUROPE_2_RED49.fbn"
CALIBRATION = repo / "firmware/gdfs.bin"
PROFILE = repo / "profiles/w810-r4ea031.json"


def native():
    (a, img), = chunks(records(MAIN))
    return a, bytearray(img)


def parse(path):
    base, out = 0, []
    for n, line in enumerate(path.read_text("cp1251").splitlines(), 1):
        line = line.split(";")[0].strip()
        if not line:
            continue
        if re.fullmatch(r"[+-][0-9a-fA-F]+", line):
            base = int(line, 16)
            continue
        m = re.fullmatch(r"([0-9a-fA-F]+)\s*:\s*([0-9a-fA-F]+)\s+([0-9a-fA-F]+)", line)
        if not m or len(m[2]) != len(m[3]) or len(m[2]) % 2:
            sys.exit(f"{path.name}, строка {n} не разобрана: {line}")
        out.append((int(m[1], 16) + base, bytes.fromhex(m[2]), bytes.fromhex(m[3])))
    if not out:
        sys.exit(f"{path.name}: в патче нет изменений")
    return out


def apply(img, a0, path):
    for a, old, new in parse(path):
        o = a - a0
        if o < 0 or img[o:o + len(old)] != old:
            have = img[max(o, 0):max(o, 0) + len(old)].hex()
            sys.exit(f"{path.name}: по {a:#x} ожидалось {old.hex()}, есть {have}.\n"
                     "Патч для другой версии или спорит с уже поставленным. Ничего не изменено.")
        img[o:o + len(new)] = new


def load(name):
    f = store / name / "variant.json"
    if name == "native" and not f.exists():
        return {"patches": [], "flash": None}
    if not f.exists():
        sys.exit(f"нет варианта {name}")
    return json.loads(f.read_text())


def build(name, v, new=()):
    """Собрать целиком в памяти, писать только после успешной проверки."""
    v = {**v, "patches": list(v["patches"])}
    d = store / name
    a0, img = native()
    files = {p: d / "patches" / p for p in v["patches"]}
    for p in new:
        if p.name in files:
            sys.exit(f"{p.name} уже стоит")
        files[p.name] = p
    for p in files.values():
        apply(img, a0, p)
    seeds = {"main.bin": (a0, img)}
    if v["flash"]:
        nor = Path(v["flash"]).read_bytes()
        assert len(nor) == 0x4000000, "дамп NOR должен быть 64 МБ"
        nor = bytearray(nor)
        nor[a0 - NOR:a0 - NOR + len(img)] = img
        seeds = {"nor.bin": (NOR, nor)}
    else:
        for a, b in chunks(records(FS)):
            seeds[f"fs-{a:08x}.bin"] = (a, b)
        seeds["gdfs.bin"] = (GDFS, CALIBRATION.read_bytes())
    s = json.loads(PROFILE.read_text())
    region = s["regions"][0]
    region["seeds"] = sorted(({"address": a, "file": str(d / f)} for f, (a, _) in seeds.items()),
                             key=lambda x: x["address"])
    s["executable_ranges"][0].update(start=a0, end=a0 + len(img))
    s["entry"] = int.from_bytes(img[0x20:0x24], "little")
    s["dtcm_reset_record"].update(profile="cold-zero-w810-r4ea031-reset-record", address=0x4200FFCC)
    # Слова памяти DSP, которые прошивка читает до записи (неровные края 49 блоков
    # таблицы 0x443f7722; в R4DB005 — 0x443c99f2). Отличается одна пара.
    for w in s["fa_transfer"]["initial_halfwords"]:
        w["address"] = {46020: 46014, 46021: 46015}.get(w["address"], w["address"])
    (d / "patches").mkdir(parents=True, exist_ok=True)
    for p in new:
        shutil.copyfile(p, d / "patches" / p.name)
    for f, (_, b) in seeds.items():
        t = d / (f + ".new")
        t.write_bytes(b)
        t.replace(d / f)
    v["patches"] = list(files)
    (d / "variant.json").write_text(json.dumps(v, ensure_ascii=False, indent=1))
    (work / "input").mkdir(exist_ok=True)
    (work / f"input/fw-{name}.json").write_text(json.dumps(s))
    print(f"{name}: патчей {len(files)}, профиль fw-{name}.json")


def main(cmd="list", *a):
    if cmd == "list":
        for f in sorted(store.glob("*/variant.json")):
            v = json.loads(f.read_text())
            print(f"{f.parent.name}  (флеш: {v['flash'] or 'заводская'})")
            for p in v["patches"]:
                print("   +", p)
        return
    if cmd == "check":
        for p in a:
            a0, img = native()
            apply(img, a0, Path(p))
            print("подходит:", Path(p).name)
        return
    if cmd not in ("new", "add", "remove", "flash") or not a:
        sys.exit(__doc__)
    name, rest = a[0], a[1:]
    if not re.fullmatch(r"[a-z0-9_-]+", name):
        sys.exit("имя: латинские строчные, цифры, - и _")
    if cmd == "new":
        if (store / name).exists():
            sys.exit(f"{name} уже есть")
        src = rest[0] if rest else "native"
        v = load(src)
        if name == "native":
            return build(name, v)
        return build(name, {"patches": [], "flash": v["flash"]},
                     [store / src / "patches" / p for p in v["patches"]])
    if cmd == "flash" and len(rest) == 1:
        return build(name, {**load(name), "flash": None if rest[0] == "-" else str(Path(rest[0]).resolve())})
    if name == "native":
        sys.exit("native не патчится: сделайте вариант командой new")
    v = load(name)
    if cmd == "add" and rest:
        return build(name, v, [Path(p) for p in rest])
    if cmd == "remove" and rest:
        gone = [Path(p).name for p in rest]
        if set(gone) - set(v["patches"]):
            sys.exit("не стоит: " + ", ".join(set(gone) - set(v["patches"])))
        build(name, {**v, "patches": [p for p in v["patches"] if p not in gone]})
        for p in gone:
            (store / name / "patches" / p).unlink()
        return
    sys.exit(__doc__)


for need in (MAIN, FS, CALIBRATION):
    if not need.exists():
        sys.exit(f"нет файла {need}, см. firmware/README.md")
main(*sys.argv[1:])
