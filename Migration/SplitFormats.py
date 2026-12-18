"""Stage 2: split Drivers/Formats (one folder of ~60 formats) into a driver folder per family. Each family is a
component with the shape of RULES.md; its headers stay include/formats/<x>.hpp, so no #include changes. The engine the
families share (the format description engine, detection, inspect, the XEX engine) stays in Drivers/Formats.
Moves with git mv; writes Migration/split_formats_map.json (old -> new)."""
import json, subprocess, sys
from pathlib import Path
R = Path(__file__).resolve().parent.parent
OLD = R / "Drivers" / "Formats"
FAMILIES = {
    "Formats.Windows": ("Windows and DOS programs: PE, NE, LE/LX and VxD, MZ and its packers (EXEPACK, PKLITE, UPX), OMF, resources.",
        "pe pe_functions ne le le_parts le_w4 le_internal mzfile dos dos_unpack exepack exepack_original pklite upx upx_command "
        "vxdfile resources stubjoin omf winnt_layouts winnt_layouts_check x64_detect"),
    "Formats.Archives": ("Archives, compression and disc images: CAB and LZX, deflate, ZIP, ISO 9660, disc images and CDI.",
        "cab cab_command lzx deflate zip iso9660 disc_image disc_test_image cdi cdi_test_image"),
    "Formats.Xbox": ("Xbox, Xbox 360 and Xbox One: XEX and its imports, the 360 module image, STFS/GDF/FATX volumes and the "
        "rest of xbox/, XWB banks, and the PowerPC images they hold.",
        "xex xex_imports xex_test_image x360_module_image xboxone xboxone_test_image xwb powerpc_image ppc_elf ppc_program ppc_segment xbox"),
    "Formats.Consoles": ("Cartridges, discs and executables of the game consoles and home computers, from the Atari 2600 to the PS5's "
        "neighbours: one reader each, and the consoles' function-ID tables.",
        "atari2600 atari5200 atari7800 coleco cpc chf gb gba genesis intv jaguar lynx lynx_test_image msx n3ds n64 nds neogeo nes ngp o2 "
        "pce pce_test_image sega32x segacd segacd_test_image sms snes snes_test_image vb vectrex vectrex_test_image wonderswan zx threedo "
        "saturn dreamcast psx ps2 ps3 psp vita orbis orbis_test_image dol gekko_map nro mips_elf nid_data nid_tables console_detect"),
    "Formats.Media": ("Pictures, sounds and fonts: PNG, the graphics and TrueType readers, media files, and screen capture.",
        "media media_command png gfx gfx_ttf gfx_os2_ranges fonts capture"),
}
def git(*a):
    subprocess.run(["git", *a], cwd=R, check=True, stdout=subprocess.DEVNULL)
moved = {}
def move(src: Path, dst: Path):
    dst.parent.mkdir(parents=True, exist_ok=True)
    git("mv", str(src.relative_to(R)), str(dst.relative_to(R)))
    moved[src.relative_to(R).as_posix()] = dst.relative_to(R).as_posix()
for comp, (desc, stems) in FAMILIES.items():
    new = R / "Drivers" / comp
    for stem in stems.split():
        hits = 0
        for side, rel in (("include", Path("formats")), ("src", Path()), ("tests", Path()), ("tests", Path("include/formats"))):
            base = OLD / side / rel
            for cand in [base / stem] + [base / f"{stem}{ext}" for ext in (".hpp", ".h", ".inc", ".cpp")] + [base / f"{stem}_test.cpp"]:
                if cand.exists():
                    move(cand, new / side / rel / cand.name); hits += 1
        if not hits: sys.exit(f"{stem}: nothing to move")
    (new / "component.json").write_text(json.dumps({
        "name": comp, "kind": "lib", "layer": "driver", "prefix": "", "description": desc,
        "dependencies": ["Formats.lib", "Runtime.lib", "Core.Base.lib", "Core.Knowledge.lib"], "exports": [],
        "migrated": {"from": ["src/formats"], "target": "cb_formats", "split_from": "Drivers/Formats"}}, indent=2) + "\n", encoding="utf-8")
    (new / "README.md").write_text(f"# {comp}\n\n{desc}\n\nSplit from Drivers/Formats by Migration/SplitFormats.py. Its headers keep their names "
                                   "(`formats/<x>.hpp`); it is built into cb_formats with the engine in Drivers/Formats until the drivers become DLLs.\n", encoding="utf-8")
    git("add", str((new / "component.json").relative_to(R)), str((new / "README.md").relative_to(R)))
(R / "Migration" / "split_formats_map.json").write_text(json.dumps(moved, indent=1) + "\n", encoding="utf-8")
print(len(moved), "moved")
