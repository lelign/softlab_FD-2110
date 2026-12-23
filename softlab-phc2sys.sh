#!/bin/bash
BOARD_ID=$(ls /sys/class/forward/ | head -n 1 | sed 's/fd2110-//')
PTP_DEV=$(ls -l /sys/class/ptp/ | grep "fd2110-${BOARD_ID}" | awk '{print $9}')

if [ -z "$PTP_DEV" ]; then
    PTP_DEV=$(find /sys/class/forward/fd2110-${BOARD_ID}/ -name "ptp[0-9]*" -printf "%f\n" | head -n 1)
fi

# Запуск процесса слежения за временем ядра с лимитом частоты -L 0, чтобы убрать варнинги
#exec /usr/sbin/phc2sys -S 1.0 -s /dev/${PTP_DEV} -c CLOCK_REALTIME -m -O 0 -F 0.1 -L 0 -s /var/run/forward/ptp-${BOARD_ID}
exec /usr/sbin/phc2sys -S 1.0 -s /dev/${PTP_DEV} -c CLOCK_REALTIME -m -O 0 -F 0.0