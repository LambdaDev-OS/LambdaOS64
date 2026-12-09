#!/bin/bash

FILE="/mnt/etc/autostart"

echo "Config for /etc/autostart"
echo "Write CTRL^D"

INPUT=$(cat)

if [ -z "$INPUT" ]; then
    echo -e "\nNo input found!"
    exit 1
fi

read -p "Overwrite (u) | Add (a): " MODE

SUDO_CMD=""

if [ ! -w "$FILE" ] && [ ! -w "$(dirname "$FILE")" ]; then
    SUDO_CMD="sudo"
fi

if [[ "$MODE" == "u" || "$MODE" == "U" ]]; then
    printf "%s\n" "$INPUT" | $SUDO_CMD tee "$FILE" > /dev/null
    echo "Finished!"
elif [[ "$MODE" == "a" || "$MODE" == "A" ]]; then
    printf "%s\n" "$INPUT" | $SUDO_CMD tee -a "$FILE" > /dev/null
    echo "Finished!"
else
    echo "Invalid argument!"
    exit 1
fi
