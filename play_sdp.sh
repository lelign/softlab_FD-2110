#!/bin/bash
set -e

SDP_FILE="${1:-new.sdp}"
IFACE="enp1s0d1"

if [[ ! -f "$SDP_FILE" ]]; then
    echo "Ошибка: файл '$SDP_FILE' не найден."
    echo "Использование: $0 <путь_к_файлу.sdp>"
    exit 1
fi

# 1. Извлечение базовых параметров из SDP
ADDR=$(grep -oP '(?<=c=IN IP4 )[^/ \r\n]+' "$SDP_FILE" | head -n 1)
PORT=$(grep -oP '(?<=m=video )[0-9]+' "$SDP_FILE" | head -n 1)
PT=$(grep -oP '(?<=RTP/AVP )[0-9]+' "$SDP_FILE" | head -n 1)
SAMPLING=$(grep -oP '(?<=sampling=)[^; \r\n]+' "$SDP_FILE" | head -n 1)
WIDTH=$(grep -oP '(?<=width=)[0-9]+' "$SDP_FILE" | head -n 1)
HEIGHT=$(grep -oP '(?<=height=)[0-9]+' "$SDP_FILE" | head -n 1)
DEPTH=$(grep -oP '(?<=depth=)[0-9]+' "$SDP_FILE" | head -n 1)

# 2. Извлечение опциональных вещательных параметров ST 2110-20
COLORIMETRY=$(grep -oP '(?<=colorimetry=)[^; \r\n]+' "$SDP_FILE" | head -n 1 || true)
HAS_INTERLACE=$(grep -E 'a=fmtp:.*interlace' "$SDP_FILE" || true)
SRC_IP=$(grep -oP '(?<=a=source-filter: incl IN IP4 )[0-9.]+ [0-9.]+' "$SDP_FILE" | awk '{print $2}' | head -n 1 || true)

# Значения по умолчанию
DEPTH="${DEPTH:-10}"
SAMPLING="${SAMPLING:-YCbCr-4:2:2}"

# 3. Проверка системного буфера ядра (предупреждение, если меньше 64 МБ)
RMEM_MAX=$(sysctl -n net.core.rmem_max 2>/dev/null || echo 0)
if [[ "$RMEM_MAX" -lt 67108864 ]]; then
    echo "Внимание: net.core.rmem_max=$RMEM_MAX (< 64 МБ). Возможны потери пакетов!"
    echo "Рекомендуется: sudo sysctl -w net.core.rmem_max=134217728"
fi

# 4. Автоматическое добавление маршрута /32 под мультикаст-адрес из SDP
if [[ "$ADDR" =~ ^2(2[4-9]|3[0-9])\. ]]; then
    if ! ip route show "$ADDR" | grep -q "$IFACE"; then
        echo "Добавление маршрута: $ADDR/32 -> $IFACE"
        sudo ip route replace "$ADDR/32" dev "$IFACE"
    fi
fi

# 5. Формирование RTP caps
CAPS="application/x-rtp, media=(string)video, clock-rate=(int)90000, encoding-name=(string)RAW"
CAPS="$CAPS, sampling=(string)$SAMPLING, depth=(string)$DEPTH"
CAPS="$CAPS, width=(string)$WIDTH, height=(string)$HEIGHT, payload=(int)$PT"

if [[ -n "$COLORIMETRY" ]]; then
    CAPS="$CAPS, colorimetry=(string)$COLORIMETRY"
fi

# 6. Настройка постобработки (многопоточный videoconvert + деинтерлейсинг при необходимости)
POST_PROC="videoconvert n-threads=4"
SCAN_MODE="progressive"
if [[ -n "$HAS_INTERLACE" ]]; then
    POST_PROC="capssetter caps=\"video/x-raw,interlace-mode=(string)interleaved\" ! deinterlace ! videoconvert n-threads=4"
    SCAN_MODE="interlaced"
fi

# 7. Настройка опций udpsrc (128 МБ буфер, привязка к интерфейсу, опционально SSM)
UDPSRC_OPTS="address=$ADDR port=$PORT multicast-iface=$IFACE buffer-size=134217728"
if [[ -n "$SRC_IP" ]]; then
    UDPSRC_OPTS="$UDPSRC_OPTS multicast-source=$SRC_IP"
fi

# 8. Автопоиск актуального файла авторизации Xwayland/X11 для вывода окна
XAUTH_FILE=$(find /run/user/$(id -u)/ -maxdepth 1 -name ".mutter-Xwaylandauth.*" 2>/dev/null | head -n 1)
export DISPLAY=:0
[[ -n "$XAUTH_FILE" ]] && export XAUTHORITY="$XAUTH_FILE"

echo "=================================================="
echo "Файл SDP:    $SDP_FILE"
echo "Поток:       $ADDR:$PORT (PT=$PT)${SRC_IP:+ [SSM от $SRC_IP]}"
echo "Формат:      ${WIDTH}x${HEIGHT} | $SCAN_MODE | $SAMPLING | ${DEPTH}-bit${COLORIMETRY:+ | $COLORIMETRY}"
echo "Интерфейс:   $IFACE (буфер 128 МБ)"
echo "=================================================="

exec gst-launch-1.0 udpsrc $UDPSRC_OPTS \
  caps="$CAPS" ! \
  queue max-size-bytes=134217728 max-size-buffers=0 max-size-time=0 ! \
  rtpvrawdepay ! \
  queue max-size-buffers=4 leaky=downstream ! \
  $POST_PROC ! xvimagesink sync=false
