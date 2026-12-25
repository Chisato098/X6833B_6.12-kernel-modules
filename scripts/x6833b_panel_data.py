#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Emit the V908 panel register lists and timings from local X6833B modules.

Requires pyelftools and llvm-objdump. Only verified hardware data goes into the
header. Do not add the input .ko files or the vendor ramdisk to the repository.
"""

import argparse
import hashlib
import io
import re
import struct
import subprocess
from pathlib import Path

from elftools.elf.elffile import ELFFile


PANELS = {
    "nt36672e": ("nt36672e_fhdp_dsi_vdo_hx_hx_120hz_x6833b.ko",
                 "0efe7c06e148869d0ed69d1a8de5a3525d46eef52fbce007d8c9f8a42cf19d52"),
    "ili7807s": ("ili7807s_fhdp_dsi_vdo_txd_boe_120hz_x6833b.ko",
                 "58aa1103c8bb80289aa9ceab7b4717908d4a522a3813c2bac38ee375cce3e510"),
}

DSC_FIELDS = """enable dual_dsc_enable bdg_dsc_enable ver slice_mode rgb_swap dsc_cfg
    rct_on bit_per_channel dsc_line_buf_depth bp_enable bit_per_pixel pic_height
    pic_width slice_height slice_width chunk_size xmit_delay dec_delay scale_value
    increment_interval decrement_interval line_bpg_offset nfl_bpg_offset
    slice_bpg_offset initial_offset final_offset flatness_minqp flatness_maxqp
    rc_model_size rc_edge_factor rc_quant_incr_limit0 rc_quant_incr_limit1
    rc_tgt_offset_hi rc_tgt_offset_lo""".split()


def require(condition, message):
    if not condition:
        raise ValueError(message)


def obj(elf, name):
    table = elf.get_section_by_name(".symtab")
    require(table is not None, "unstripped module required")
    matches = table.get_symbol_by_name(name)
    require(matches and len(matches) == 1, f"missing or ambiguous symbol: {name}")
    sym, = matches
    offset, size = sym["st_value"], sym["st_size"]
    data = elf.get_section(sym["st_shndx"]).data()[offset:offset + size]
    require(sym["st_info"]["type"] == "STT_OBJECT" and len(data) == size, name)
    return data


def novatek(elf, section, count):
    entries = []
    raw = obj(elf, section)
    require(len(raw) == count * 128, section)
    for cmd, size, payload in struct.iter_unpack("<IB123s", raw):
        if cmd == 0xfffc:
            entries.append(size)
        else:
            require(cmd <= 0xff and size <= len(payload), f"{section}: {cmd:#x}, {size}")
            entries.append(bytes([cmd]) + payload[:size])
    return entries


def ilitek(elf, path, func, start, end, delays):
    # Each V908 ILI write references a constant in .rodata. Check the call
    # order, length and packet type instead of relying on symbol name order.
    rodata = elf.get_section_by_name(".rodata").data()
    lines = subprocess.check_output(["llvm-objdump", "-dr", "--no-show-raw-insn",
                                     f"--disassemble-symbols={func}", path], text=True).splitlines()
    offset, entries = start, []
    for i, line in enumerate(lines):
        if "R_AARCH64_CALL26" not in line:
            continue
        call = line.split()[-1]
        prev = "\n".join(lines[i - 9:i])
        if call == "msleep":
            ms = re.findall(r"mov\s+w0, #0x([a-f0-9]+)", prev)
            require(ms, "missing ILI delay argument")
            entries.append(int(ms[-1], 16))
        if not call.startswith("mipi_dsi_"):
            continue
        target, = re.findall(r"R_AARCH64_ADD_ABS_LO12_NC\s+\.rodata\+0x([a-f0-9]+)", prev)
        arg, = re.findall(r"mov\s+w2, #0x([a-f0-9]+)", prev)
        length = int(arg, 16)
        require(int(target, 16) == offset and 0 < length <= 255, line)
        packet = rodata[offset:offset + length]
        expected = "mipi_dsi_dcs_write_buffer" if packet[0] < 0xb0 else "mipi_dsi_generic_write"
        require(call == expected and len(packet) == length, line)
        entries.append(packet)
        offset += length
    require(end == offset and [d for d in entries if isinstance(d, int)] == delays, func)
    return entries


def commands(name, entries):
    print(f"static const u8 {name}[] = {{")
    for entry in entries:
        if isinstance(entry, int):
            print(f"\tWAIT_MS({entry}),")
            continue
        rows = [", ".join(f"0x{x:02x}" for x in entry[i:i + 10]) for i in range(0, len(entry), 10)]
        print("\tWRITE_DSI(" + ",\n\t\t  ".join(rows) + "),")
    print("};\n")


def verify_packets(module, symbol, entries):
    expected = b"".join(bytes((0, op)) if isinstance(op, int) else bytes([len(op)]) + op
                        for op in entries)
    require(obj(module, symbol) == expected, f"{symbol} packets or delays differ from V908")


def modes(name, elf, module):
    prefix = "performance_mode" if name == "nt36672e" else "switch_mode"
    print(f"static const struct drm_display_mode {name}_modes[] = {{")
    rates = (120, 90, 60)
    if module:
        compiled = obj(module, name + "_modes")
        stride, rem = divmod(len(compiled), len(rates))
        require(not rem and stride >= 28, "unexpected DRM mode layout")
    for index, hz in enumerate(rates):
        data = obj(elf, f"{prefix}_{hz}hz")
        if module:
            # clock, geometry, scan and mode flags precede any struct layout changes.
            offset = index * stride
            require(compiled[offset:offset + 28] == data[:28], f"{name} {hz} Hz timings differ")
        clk, x, hs, he, ht, skew, y, vs, ve, vt, scan = struct.unpack_from("<I10H", data)
        require((x, y, skew, scan) == (1080, 2460, 0, 0), name)
        require(round(1000 * clk / ht / vt) == hz and x < hs < he < ht and y < vs < ve < vt, name)
        print(f"\tX6833B_MODE({clk}, {hs}, {he}, {ht}, {vs}, {ve}, {vt}),")
    print("};\n")


def extension(name, elf):
    keys = ("ext_params", "ext_params_mode_1", "ext_params_mode_2") if name == "nt36672e" else (
        "ext_params_120hz", "ext_params_90hz", "ext_params_60hz")
    raw, = {obj(elf, key) for key in keys}
    fields = struct.unpack("<15226I", raw)
    require(fields[687] == 9 and fields[720] == 1, "unexpected color or compression mode")
    require((fields[732], fields[733], fields[735]) == (2460, 1080, 540), name)
    known = {4, 658, 659, 660, 668, 687, 704, 705, 781, *range(720, 755)}
    require(not any(v for i, v in enumerate(fields) if i not in known), "unknown nonzero panel parameter")
    print(f"static const struct mtk_panel_params {name}_params = {{")
    print(f"\t.data_rate = {fields[4]},")
    if fields[659]:
        require(fields[658:661] == (1, 1, 0x9c010a) and fields[668] == 0x010d, "ESD commands")
        print("\t.cust_esd_check = 1,\n\t.esd_check_enable = 1,")
        print("\t.lcm_esd_check_table = {")
        print("\t\t{ .cmd = 0x0a, .count = 1, .para_list = { 0x9c } },")
        print("\t\t{ .cmd = 0x0d, .count = 1, .para_list = { 0x00 } },\n\t},")
    print("\t.lcm_color_mode = MTK_DRM_COLOR_MODE_DISPLAY_P3,")
    print(f"\t.physical_width_um = {fields[704]},\n\t.physical_height_um = {fields[705]},")
    output = ("MTK_PANEL_SINGLE_PORT", "MTK_PANEL_DSC_SINGLE_PORT")[fields[781]]
    print(f"\t.output_mode = {output},\n\t.dsc_params = {{")
    for field, value in zip(DSC_FIELDS, fields[720:755], strict=True):
        if value:
            print(f"\t\t.{field} = {value},")
    print("\t},\n};")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("drivers", type=Path, help="local V908 vendor ramdisk module directory")
    parser.add_argument("--verify-module", type=Path, help="also compare unstripped panel-x6833b.ko")
    args = parser.parse_args()
    module = ELFFile(io.BytesIO(args.verify_module.read_bytes())) if args.verify_module else None
    print("/* SPDX-License-Identifier: GPL-2.0-only */")
    print("/* Generated by scripts/x6833b_panel_data.py from X6833B V908 hardware settings. */")
    for name, (filename, digest) in PANELS.items():
        path = args.drivers / filename
        require(hashlib.sha256(path.read_bytes()).hexdigest() == digest, f"unexpected V908 module: {path}")
        with path.open("rb") as stream:
            elf = ELFFile(stream)
            if name == "nt36672e":
                init = novatek(elf, "lcm_initialization_setting", 360)
                suspend = novatek(elf, "lcm_suspend_setting", 4)
                require(init[-4:] == [b"\x11", 120, b"\x29", 20], name)
            else:
                init = ilitek(elf, path, "lcm_panel_init", 0x60a, 0x968, [80, 10])
                suspend = ilitek(elf, path, "lcm_unprepare", 0x608, 0x60a, [20, 100])
                require(len(init) == 319 and init[-3:] == [b"\x29\0", 10, b"\x35\0"], name)
            require(suspend == [b"\x28", 20, b"\x10", 120 if name == "nt36672e" else 100], name)
            print(f"\n/* {name}: {len(init)} initialization operations. */")
            commands(name + "_init", init)
            commands(name + "_suspend", suspend)
            if module:
                verify_packets(module, name + "_init", init)
                verify_packets(module, name + "_suspend", suspend)
            modes(name, elf, module)
            extension(name, elf)


if __name__ == "__main__":
    main()
