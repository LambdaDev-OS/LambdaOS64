#!/usr/bin/env bash
set -euo pipefail

cd "$(dirname "$0")"

CONFIG_DIR="config"
IMAGES=(
    "build/fat.img"
    "build/lambdaos.iso"
)

MNT=$(mktemp -d)
LOOP=""

cleanup() {
    if mountpoint -q "$MNT"; then
        sudo umount "$MNT"
    fi

    if [[ -n "$LOOP" ]]; then
        sudo losetup -d "$LOOP"
    fi

    rmdir "$MNT"
}

trap cleanup EXIT

if [[ ! -d "$CONFIG_DIR" ]]; then
    echo "Config directory missing!"
    exit 1
fi

for img in "${IMAGES[@]}"; do
    if [[ ! -f "$img" ]]; then
        echo "Skipping missing image: $img"
        continue
    fi

    echo "==> Updating $img"

    LOOP=$(sudo losetup -fP --show "$img")

    if [[ ! -b "${LOOP}p1" ]]; then
        echo "Partition 1 not found in $img"
        exit 1
    fi

    sudo mount -t vfat "${LOOP}p1" "$MNT"

    sudo mkdir -p "$MNT/etc"
    sudo cp -rv "$CONFIG_DIR/." "$MNT/etc/"

    sudo umount "$MNT"
    sudo losetup -d "$LOOP"
    LOOP=""

    echo "Updated: $img"
done

echo "All configs synchronized!"
