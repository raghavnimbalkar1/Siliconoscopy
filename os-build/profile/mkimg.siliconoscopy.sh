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
    # Stream to the caller on fd 3. No second copy of the ISO in the build VM.
    xorrisofs -quiet -o - -V "$MEDIA" -r -J -follow-links \
        -isohybrid-mbr /usr/share/syslinux/isohdpfx.bin \
        -b boot/syslinux/isolinux.bin -c boot/syslinux/boot.cat \
        -no-emul-boot -boot-load-size 4 -boot-info-table \
        -eltorito-alt-boot -e boot/efi.img -no-emul-boot -isohybrid-gpt-basdat \
        "$DESTDIR" >&3
}
