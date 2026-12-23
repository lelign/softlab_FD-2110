#!/bin/bash
set -e

# 1. Автоматически находим серийный номер платы (например, 210016 или 210018)
#BOARD_ID=$(ls /sys/class/forward/ | head -n 1 | sed 's/fd2110-//')

# Ожидание инициализации платы СофтЛаб (макс. 15 секунд)
MAX_ATTEMPTS=15
ATTEMPT=0

while [ -z "$BOARD_ID" ]; do
    BOARD_ID=$(ls /sys/class/forward/ 2>/dev/null | head -n 1 | sed 's/fd2110-//')
    
    if [ -n "$BOARD_ID" ]; then
        break
    fi
    
    ATTEMPT=$((ATTEMPT + 1))
    if [ "$ATTEMPT" -ge "$MAX_ATTEMPTS" ]; then
        echo "Ошибка: Превышен таймаут ожидания платы SoftLab FD-2110 в /sys/class/forward/" >&2
        exit 1
    fi
    
    sleep 1
done

if [ -z "$BOARD_ID" ]; then
    echo "Ошибка: Плата SoftLab FD-2110 не найдена в /sys/class/forward/"
    exit 1
fi

# 2. Поиск индекса ptpX через системный класс ptp
PTP_DEV=$(ls -l /sys/class/ptp/ | grep "fd2110-${BOARD_ID}" | awk '{print $9}')

if [ -z "$PTP_DEV" ]; then
    PTP_DEV=$(find /sys/class/forward/fd2110-${BOARD_ID}/ -name "ptp[0-9]*" -printf "%f\n" | head -n 1)
fi

if [ -z "$PTP_DEV" ]; then
    echo "Ошибка: Устройство PTP для платы fd2110-${BOARD_ID} не найдено"
    exit 1
fi

echo "=== SoftLab Автоматизация ==="
echo "Найдена плата: $BOARD_ID"
echo "Используются часы: /dev/$PTP_DEV"

# Шаг 1: Полностью уничтожаем старый конфиг
rm -f /etc/forward/ptp-${BOARD_ID}.conf

# Шаг 2: Записываем эталонный вещательный конфиг со снятыми лимитами на прыжки
cat << EOF > /etc/forward/ptp-${BOARD_ID}.conf
[global]
clientOnly              1
clock_type              OC
network_transport       UDPv4
delay_mechanism         E2E
time_stamping           hardware
use_syslog              1
verbose                 1
logging_level           6
domainNumber            127

# Разрешаем делать прыжки времени любой величины в любой момент (0.0 = без ограничений)
# step_threshold          0.0
# first_step_threshold    0.0
# Шагать жестко, если разрыв больше 1 миллисекунды (убирает плавное стягивание)
step_threshold          0.001
first_step_threshold    0.0
# Снимаем лимит застревания частоты, чтобы контроллер мгновенно отрабатывал сдвиг шкал
EOF

# Шаг 3: Сбрасываем дрейф частоты чипа платы в ноль, чтобы сервопривод не "ослеп"
/usr/sbin/phc_ctl /dev/${PTP_DEV} freq 0

# Шаг 4: Делаем жесткий пинок времени из системы Ubuntu в чип платы (убирает разрыв 57 лет)
/usr/sbin/phc_ctl /dev/${PTP_DEV} set

# Шаг 5: Перезапускаем оригинальный сервис СофтЛаб
/usr/bin/systemctl restart forward-ptp@${BOARD_ID}.service

echo "Синхронизация успешно запущена, ptp4l сам выполнит прыжок в TAI домена 127!"
