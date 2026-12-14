# Loaded by Alpine aports/scripts/mkimage.sh in an isolated plugin directory.
profile_siliconoscopy() {
    arch=x86_64
    image_name=siliconoscopy
    image_ext=iso
    output_format=siliconoscopy
    output_filename=siliconoscopy-x86_64.iso
}

section_appliance() {
    build_section appliance "$MEDIA"
}

build_appliance() {
    export WORKDIR
    mkdir -p "$DESTDIR/live" "$DESTDIR/boot"
    ln -s "$PAYLOAD/root.squashfs" "$DESTDIR/live/root.squashfs"
    cp "$ROOT/boot/vmlinuz-lts" "$DESTDIR/boot/linux"
    "$OS/initramfs/pack" "$WORKDIR/ramdisk.zst"
    cat "$ROOT/boot/intel-ucode.img" "$ROOT/boot/amd-ucode.img" \
        "$WORKDIR/ramdisk.zst" >"$DESTDIR/boot/initrd"
    "$OS/media/bootloaders" "$DESTDIR"
}

create_image_siliconoscopy() {
    # Keep both appended partitions outside the ISO extent. Partition 2 is
    # the same EFI filesystem used by the optical El Torito boot entry.
    esp=$WORKDIR/efi.img
    reports=$WORKDIR/reports.img
    truncate -s 64M "$reports"
    mkfs.fat -F32 -n SC_REPORTS -i "$(echo "$DIGEST" | cut -c1-8)" "$reports"
    printf '%s\n' "$DIGEST" >"$WORKDIR/SILICON.ID"
    mcopy -i "$reports" "$WORKDIR/SILICON.ID" ::SILICON.ID
    # Stream to the caller on fd 3. No second copy of the ISO in the build VM.
    xorrisofs -quiet -o - -V "$MEDIA" -r -J -follow-links \
        -isohybrid-mbr /usr/share/syslinux/isohdpfx.bin \
        -b boot/syslinux/isolinux.bin -c boot/syslinux/boot.cat \
        -no-emul-boot -boot-load-size 4 -boot-info-table \
        -append_partition 2 0xef "$esp" -append_partition 3 0x0c "$reports" \
        -eltorito-alt-boot -e '--interval:appended_partition_2:all::' -no-emul-boot \
        "$DESTDIR" >&3
}
