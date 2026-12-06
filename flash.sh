#!/usr/bin/env bash
# Прошивка платы: прошивка + файловая система LittleFS (веб-страницы и конфиги).
#
# Использование:
#   ./flash.sh [опции] [профиль ...]
#
# Файловая система собирается так: берётся всё из data/, затем поверх копируются
# файлы из MySettings/<профиль>/ (в порядке перечисления). Так личные настройки
# (пароли Wi-Fi, MQTT) лежат в MySettings/ (он в .gitignore) и не попадают в git.
# Если профиль не указан, используется MySettings/default (если папка есть).
#
# Опции:
#   --fw       только прошивка
#   --fs       только файловая система
#   --port P   порт (по умолчанию /dev/ttyUSB0 или $PORT)
#   --env E    сборка из platformio.ini: d1 (Wemos D1, по умолчанию) или psf_b04
#              (eWeLink на 4 реле: перед прошивкой GPIO0 замкнуть на GND и включить питание)
#   --monitor  после прошивки открыть монитор порта
#   -h         справка
#
# ВНИМАНИЕ: заливка файловой системы стирает ВСЕ файлы на плате, включая
# настройки, изменённые через веб-интерфейс.

set -euo pipefail

cd "$(dirname "$0")"

PIO=$(command -v pio || true)
[[ -z "$PIO" ]] && PIO="$HOME/.platformio/penv/bin/pio"
[[ -x "$PIO" ]] || { echo "Не найден PlatformIO (pio)"; exit 1; }

PORT="${PORT:-/dev/ttyUSB0}"
ENV="d1"
DO_FW=1
DO_FS=1
MONITOR=0
PROFILES=()

while [[ $# -gt 0 ]]; do
    case "$1" in
        --fw) DO_FW=1; DO_FS=0 ;;
        --fs) DO_FW=0; DO_FS=1 ;;
        --port) PORT="$2"; shift ;;
        --env) ENV="$2"; shift ;;
        --monitor) MONITOR=1 ;;
        -h|--help) sed -n '2,23p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
        -*) echo "Неизвестная опция: $1"; exit 1 ;;
        *) PROFILES+=("$1") ;;
    esac
    shift
done

if [[ ${#PROFILES[@]} -eq 0 && -d MySettings/default ]]; then
    PROFILES=(default)
fi

[[ -e "$PORT" ]] || { echo "Порт $PORT не найден. Плата подключена?"; exit 1; }

if [[ $DO_FW -eq 1 ]]; then
    echo "=== Сборка и прошивка $ENV (порт $PORT) ==="
    "$PIO" run -e "$ENV" -t upload --upload-port "$PORT"
fi

if [[ $DO_FS -eq 1 ]]; then
    STAGE=".pio/fs_data"
    echo "=== Подготовка файловой системы в $STAGE ==="
    rm -rf "$STAGE"
    mkdir -p "$STAGE"
    cp -a data/. "$STAGE/"
    for p in "${PROFILES[@]}"; do
        dir="MySettings/$p"
        [[ -d "$dir" ]] || { echo "Профиль не найден: $dir"; exit 1; }
        echo "Профиль $p: $(cd "$dir" && ls -m -- *.json *.txt 2>/dev/null || true)"
        # копируем только конфиги, заметки (.md и пр.) не нужны на плате
        find "$dir" -maxdepth 1 -type f \( -name '*.json' -o -name '*.txt' \) -exec cp {} "$STAGE/" \;
    done
    echo "Файлы на плату: $(cd "$STAGE" && ls | tr '\n' ' ')"
    echo "=== Заливка LittleFS ==="
    PLATFORMIO_DATA_DIR="$PWD/$STAGE" "$PIO" run -e "$ENV" -t uploadfs --upload-port "$PORT"
fi

echo "=== Готово ==="

if [[ $MONITOR -eq 1 ]]; then
    "$PIO" device monitor --port "$PORT"
fi
