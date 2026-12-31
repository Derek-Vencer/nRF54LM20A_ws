"""Dongle-only signed package; reuse the pinned SDK keyboard image geometry checks."""
import hashlib
import pathlib
import struct
import subprocess
import sys
import dfu_package as common

TARGET=0x444c4d32

def package(k,image,v):
    from cryptography.hazmat.primitives import hashes
    from cryptography.hazmat.primitives.asymmetric import ec,utils
    common.image_regions(image,v)
    if not 32<=len(image)<=common.CAPACITY:
        raise ValueError("Dongle image size")
    r=common.release(v)
    manifest=struct.pack("<4sIIII32s",b"DDF1",TARGET,len(image),r,r,hashlib.sha256(image).digest())
    sig=k.sign(manifest,ec.ECDSA(hashes.SHA256()))
    k.public_key().verify(sig,manifest,ec.ECDSA(hashes.SHA256()))
    a,b=utils.decode_dss_signature(sig)
    return manifest+a.to_bytes(32,"big")+b.to_bytes(32,"big")+image

def build(key,directory,v,release_dir):
    from intelhex import IntelHex
    k=common.load_key(key)
    dest=pathlib.Path(directory)
    app=dest/"dongle_rf_probe"/"zephyr"
    boot=dest/"mcuboot"/"zephyr"
    ac,bc=common.config(app/".config"),common.config(boot/".config")
    for cfg,required in ((ac,("BOOTLOADER_MCUBOOT","MCUBOOT_BOOTLOADER_MODE_SWAP_USING_OFFSET",
       "MCUBOOT_GENERATE_CONFIRMED_IMAGE","PSA_CRYPTO","USE_DT_CODE_PARTITION","ESB",
       "NRF_GRTC_TIMER","CLOCK_CONTROL_NRF_K32SRC_RC","USBD_MAX_SPEED_FULL","USBD_MSG_DEFERRED_MODE")),
       (bc,("BOOT_SWAP_USING_OFFSET","BOOT_SIGNATURE_TYPE_ECDSA_P256","BOOT_VALIDATE_SLOT0"))):
        if any(cfg.get("CONFIG_"+s)!="y" for s in required):
            raise ValueError("Unexpected MCUboot/Dongle configuration")
        if cfg.get("CONFIG_SOC_FLASH_NRF_RRAM_UICR")=="y":
            raise ValueError("UICR not allowed")
    # Fail closed: both images have independent Kconfig and must use the
    # hardware-validated RC system LFCLK path (not the SDK XTAL/LFXO defaults).
    for name,cfg in (("Application",ac),("MCUboot",bc)):
        required=("CLOCK_CONTROL_NRF_K32SRC_RC","NRF_GRTC_TIMER",
                  "NRF_GRTC_TIMER_SOURCE_SYSTEM_LFCLK","NRF_GRTC_START_SYSCOUNTER")
        forbidden=("CLOCK_CONTROL_NRF_K32SRC_XTAL","NRF_GRTC_TIMER_SOURCE_LFXO",
                   "CORTEX_M_SYSTICK")
        if any(cfg.get("CONFIG_"+s)!="y" for s in required) or any(
            cfg.get("CONFIG_"+s)=="y" for s in forbidden
        ):
            raise ValueError(f"{name}: Bootloader Startup Fix1 requires GRTC/SYSTEM_LFCLK/RC")
        print(f"{name}: GRTC/SYSTEM_LFCLK/RC verified")
    if any(ac.get("CONFIG_"+s)=="y" for s in ("BT","ESB_MPSL_TIMESLOT","PM","CORTEX_M_SYSTICK","CLOCK_CONTROL_NRF_K32SRC_XTAL","UDC_DRIVER_HIGH_SPEED_SUPPORT_ENABLED")):
        raise ValueError("RF/USB baseline changed")
    for cfg,name in ((ac,"CONFIG_MCUBOOT_SIGNATURE_KEY_FILE"),(bc,"CONFIG_BOOT_SIGNATURE_KEY_FILE")):
        if not cfg.get(name) or pathlib.Path(cfg[name]).resolve()!=pathlib.Path(key).resolve():
            raise ValueError("Wrong signing key")
    imgtool=pathlib.Path.cwd()/"bootloader/mcuboot/scripts/imgtool.py"
    signed,confirmed=app/"zephyr.signed.bin",app/"zephyr.signed.confirmed.bin"
    for f in (signed,confirmed):
        subprocess.run([sys.executable,str(imgtool),"verify","-k",str(key),str(f)],check=True)
    image,cb=signed.read_bytes(),confirmed.read_bytes()
    common.validate_images(image,cb,v,int(bc.get("CONFIG_MCUBOOT_BOOT_MAX_ALIGN","8"),0))
    bh,ah=IntelHex(str(boot/"zephyr.hex")),IntelHex()
    ah.puts(common.PRIMARY_START,cb)
    if bh.minaddr()!=0 or any(a<0 or b>0xf800 for a,b in bh.segments()):
        raise ValueError("Unexpected bootloader range")
    if any(a<0x10000 or b>0x102000 for a,b in ah.segments()):
        raise ValueError("Unexpected primary range")
    bh.merge(ah,overlap="error")
    output=pathlib.Path(release_dir)
    output.mkdir(parents=True,exist_ok=True)
    dfu=output/f"dongle_v{v}.ddfu"
    hx=output/f"dongle_bootstrap_v{v}.hex"
    if dfu.exists() or hx.exists():
        raise FileExistsError("Archive prior release before rebuilding; signed bytes may differ")
    dfu.write_bytes(package(k,image,v))
    bh.write_hex_file(str(hx))
    for f in (dfu,hx):
        f.with_name(f.name+".sha256").write_text(hashlib.sha256(f.read_bytes()).hexdigest()+"  "+f.name+"\n")
    print("Dongle-only compile/test:",hx,dfu)
    print("Bootstrap contains only boot+primary; no UICR, storage, secondary. Verify erase plan on dedicated lab PCBA.")

if __name__=="__main__":
    op,*args=sys.argv[1:]
    if op=="release":print(common.release(args[0]))
    elif op=="config":
        a,b,c,d=common.version(args[0])
        pathlib.Path(args[1]).write_text(f'CONFIG_MCUBOOT_IMGTOOL_SIGN_VERSION="{a}.{b}.{c}+{d}"\n')
    elif op=="build":build(*args)
    else:raise SystemExit("config VERSION FILE | release VERSION | build KEY BUILD VERSION RELEASE_DIR")
