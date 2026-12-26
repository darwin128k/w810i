# W810i

Sony Ericsson W810i на компьютере: настоящая прошивка R4EA031 работает в эмуляторе
на основе QEMU, а окно на C и библиотеке [lh](https://github.com/darwin128K/lh) показывает корпус, экран и передаёт кнопки и звук.

## Папки

```
include/w810i/   заголовки
src/             main.c — окно, мышь, клавиатура, меню
                 w810fw.c — сборщик телефонов
src/w810i/       emulator.c — запуск QEMU, кадры, звук, сохранение
                 firmware.c, mbn.c — сборка телефона из прошивки и патчи
                 host.c, proc.c — команды в WSL, дочерние процессы
                 keys.c — кнопки, keyboard.c — клавиши компьютера
                 canvas.c — рисование, text.c — надписи
test/            проверки, эмулятор для них не нужен
assets/          корпус, шрифт и значок; копируются рядом с программой
res/             значок и манифест для файлов .exe
qemu/            правки к QEMU одним файлом
profiles/        описание железа W810 для эмулятора
patches/         патчи прошивки .vkp
firmware/        сюда кладутся файлы прошивки (в репозиторий не входят)
scripts/         сборка QEMU
subprojects/     lh (подмодуль git) и откуда Meson берёт cJSON
licenses/        авторы и условия чужих материалов
```

## Сборка

Всё собирает Meson. Нужны Meson 1.3+, CMake, Ninja и gcc; cJSON Meson скачает сам.
Библиотека lh — подмодуль: `git clone --recurse-submodules` или `git submodule update --init`.
Эмулятор работает в Linux. В Windows он собирается и запускается в WSL (Ubuntu-24.04,
пользователь root), а окно — обычная программа Windows. В Linux (для Windows — в WSL)
для сборки эмулятора нужны пакеты:

    apt install git build-essential cmake ninja-build python3 python3-venv pkg-config flex bison libglib2.0-dev zlib1g-dev

Python здесь требует система сборки QEMU, в самом проекте его нет.

Положите файлы прошивки из списка в [firmware/README.md](firmware/README.md), затем:

    meson setup build
    meson compile -C build          # окно w810phone и сборщик телефонов w810fw
    meson compile -C build qemu     # эмулятор
    meson compile -C build phone    # телефон desk, включается без SIM-карты
    meson test -C build phone

Новый телефон при первом включении спросит язык и режим USB, как настоящий.
Готовый телефон команда `phone` не трогает. Другие рабочая папка и дистрибутив WSL
задаются при настройке: `meson setup build -Dwork=/путь -Ddistro=Имя`.

### Телефоны и патчи

    build/w810fw list                      телефоны и их патчи
    build/w810fw new test desk             копия телефона desk
    build/w810fw add test мой.vkp          поставить патч
    build/w810fw remove test мой.vkp       снять патч
    build/w810fw flash test -              вернуть заводскую память

Телефон собирается заново при каждом изменении, поэтому патч снимается без следа.
Все команды покажет `w810fw help`.

## Запуск

    build/w810phone

| Ключ | Что делает |
| --- | --- |
| `ИМЯ` | какой телефон запустить, по умолчанию `desk` |
| `--scale N` | размер точки экрана, 1–4; без ключа подбирается по монитору |
| `--shift 2..6` | скорость процессора телефона, по умолчанию 3 (меньше — быстрее) |
| `--card МБ` | размер новой карты памяти, 16–2048, по умолчанию 512; `0` — без карты |
| `--mute` | без звука |
| `--work ПАПКА` | рабочая папка (или переменная `W810_WORK`), есть и у `w810fw` |
| `--distro`, `--qemu`, `--log` | дистрибутив WSL, имя программы, журнал QEMU |
| `--do "ШАГИ"` | сценарий для проверок: `wait:мс tap:кнопка click:кнопка menu:номер shot:файл stats` |

Мышь нажимает кнопки на корпусе, за корпус окно перетаскивается, колесо листает,
правая кнопка открывает меню. Клавиши: стрелки, Enter, F1/F2, Esc, Backspace, 0–9 `*` `#`,
W (Walkman), A (меню действий), P (пуск), + и −, End (питание).
В Windows цифровой блок набирает цифры при включённом NumLock, без него это стрелки.

В Linux окну нужен X11 (или XWayland), звуку — ALSA. Если звук идёт через PulseAudio
или PipeWire, поставьте пакет `libasound2-plugins`.

## Где хранится телефон

В рабочей папке, по умолчанию `/root/w810/work` (в Windows — внутри WSL):
`firmware/` — собранные телефоны, `saves/` — сохранённая память, `cards/` — карты памяти.
Память телефона записывает пункт меню «Сохранить», карта сохраняется сразу.

Положить музыку на карту, когда телефон закрыт:

    mount -o loop,offset=65536 /root/w810/work/cards/desk.img /mnt
    cp песня.mp3 /mnt/MP3/ && umount /mnt
