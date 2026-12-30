"""Checks that the built files have the shape the head unit's loader accepts, and import only what is really there."""
import re, sys
from pathlib import Path
from elftools.elf.elffile import ELFFile

NOTE = "040000000800000003000000514e58000000000000100000"


def check(path, real_libraries=()):
    """real_libraries: files copied from a head unit, to check the imports against."""
    f = ELFFile(open(path, "rb"))
    program = f.header.e_type == "ET_EXEC"
    seg = list(f.iter_segments())
    load = [s for s in seg if s["p_type"] == "PT_LOAD"]
    assert f.header.e_flags == 0x05000002, hex(f.header.e_flags)
    assert [s["p_flags"] for s in load] == [5, 6] and all(s["p_align"] == 4096 for s in load), "segments"
    assert all(s["p_offset"] % 4096 == s["p_vaddr"] % 4096 for s in load), "alignment"
    assert load[0]["p_vaddr"] == (0x100000 if program else 0)
    kinds = {s["p_type"] for s in seg}
    assert kinds == {"PT_LOAD", "PT_DYNAMIC", "PT_NOTE"} | ({"PT_PHDR", "PT_INTERP"} if program else set()), kinds
    if program:     # the kernel tells the loader about the headers only from this entry
        assert seg[0]["p_type"] == "PT_PHDR" and seg[0]["p_vaddr"] == load[0]["p_vaddr"] + f.header.e_phoff, "PT_PHDR"
        assert seg[0]["p_offset"] == f.header.e_phoff and seg[0]["p_memsz"] == 32 * len(seg), "PT_PHDR"
    assert next(s for s in seg if s["p_type"] == "PT_NOTE").data().hex() == NOTE, "QNX note"
    tags = {}
    for t in f.get_section_by_name(".dynamic").iter_tags():
        tags.setdefault(t.entry.d_tag, []).append(getattr(t, "needed", None) or getattr(t, "soname", None) or t.entry.d_val)
    assert not {"DT_GNU_HASH", "DT_TEXTREL", "DT_RELR", "DT_INIT_ARRAY", "DT_FLAGS_1"} & set(tags), tags.keys()
    end_of_rel = tags["DT_REL"][0] + tags["DT_RELSZ"][0]
    assert not tags["DT_REL"][0] <= tags["DT_JMPREL"][0] < end_of_rel, "relocations listed twice"
    # The car's graphics libraries crash a program that is not prepared for them: never at the start, only by dlopen.
    assert not [n for n in tags["DT_NEEDED"] if "screen" in n or "EGL" in n], tags["DT_NEEDED"]
    kinds = {r["r_info_type"] for s in f.iter_sections() if s["sh_type"] == "SHT_REL" for r in s.iter_relocations()}
    assert kinds <= {2, 21, 22, 23}, "relocation types %s" % kinds       # ABS32, GLOB_DAT, JUMP_SLOT, RELATIVE
    names = f.get_section_by_name(".dynsym")
    wanted = {s.name for s in names.iter_symbols() if s["st_shndx"] == "SHN_UNDEF" and s.name}
    offered = set()
    for lib in real_libraries:
        offered |= {s.name for s in ELFFile(open(lib, "rb")).get_section_by_name(".dynsym").iter_symbols() if s["st_shndx"] != "SHN_UNDEF"}
    libc = set(re.sub(r"(?m)^#.*", "", (Path(__file__).parent.parent / "src/qnx/libc.txt").read_text()).split())
    cxx = {"_Znwj", "_ZdlPv", "_ZTVN10__cxxabiv120__si_class_type_infoE"}
    if real_libraries:
        assert not wanted - offered - libc - cxx, wanted - offered - libc - cxx
    print("ok   %s: %d imports, needs %s" % (Path(path).name, len(wanted), ", ".join(tags["DT_NEEDED"])))
    return wanted & libc


if __name__ == "__main__":
    dist = Path(__file__).parent.parent / "dist/Snake"
    for name in ("nbt-snake", "menu/libSnake.so"):
        check(dist / name, sys.argv[1:])
