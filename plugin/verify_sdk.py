from argparse import ArgumentParser
from hashlib import sha256
from pathlib import Path
import re
import struct
import sys

import os
import pefile

ROOT = Path(__file__).resolve().parent
L4N_HEADER = Path(r"D:\steam\steamapps\common\Left 4 Dead 2\bin\neko\plugins\l4n_plugin.h")
GAME = L4N_HEADER.parents[3]
PROJECT = Path(os.environ.get("FLATLINE_REFERENCE", ROOT.parents[1] / "l4d2_apex_flatline_toptier"))


def read_source(path):
    source = path.read_text(encoding="utf-8-sig")
    return re.sub(r"//[^\n]*|/\*[\s\S]*?\*/", lambda m: "\n" * m[0].count("\n"), source)


def body(source, name):
    start = re.search(r"\b(?:class|abstract_class|struct)\s+" + name + r"\b\s*[^;{]*\{", source).end()
    depth = 1
    for brace in re.finditer(r"[{}]", source[start:]):
        depth += 1 if brace[0] == "{" else -1
        if not depth:
            return source[start:start + brace.start()], 1 + source.count("\n", 0, start)
    raise ValueError(f"Unclosed declaration for {name}")


def virtuals(source, name):
    content, line = body(source, name)
    return [(m[1], line + content.count("\n", 0, m.start()))
            for m in re.finditer(r"^[ \t]*virtual[^;{(]*?([~\w]+)\s*\(", content, re.M)]


def overrides(base, derived):
    result = list(base)
    inherited = {method: index for index, (method, _) in enumerate(base)}
    for method, line in derived:
        if method.startswith("~"):
            assert result[0][0].startswith("~")
            result[0] = method, line
        elif method in inherited:
            # IMaterialSystem's second Init overload is a separate slot.
            result[inherited.pop(method)] = method, line
        else:
            result.append((method, line))
    return result


def struct_fields(source, name):
    content, line = body(source, name)
    # Keep field declarations, skipping access specifiers, methods, constructors and static declarations.
    return [(m[1], m[2], m[3], line + content.count("\n", 0, m.start()))
            for m in re.finditer(
                r"^[ \t]*((?:const |unsigned )?\w+)[ \t]+(\*?[ \t]*\w+)"
                r"[ \t]*(?:\[([^\n\]]+)\])?[ \t]*;", content, re.M)
            if m[1] not in {"return", "typedef"}]


def layout(source, name):
    widths = {"bool": 1, "unsigned char": 1, "char": 1, "uint64": 8, "int": 4, "uint32": 4,
              "CRC32_t": 4, "SendPropType": 4, "CreateClientClassFn": 4, "CreateEventFn": 4,
              "ArrayLengthRecvProxyFn": 4, "RecvVarProxyFn": 4, "DataTableRecvVarProxyFn": 4}
    array_counts = {"MAX_PLAYER_NAME_LENGTH": 32, "SIGNED_GUID_LEN + 1": 33, "MAX_CUSTOM_FILES": 4}
    offset = 0
    alignment = 1
    fields = []
    for kind, declarator, count, line in struct_fields(source, name):
        width = 4 if declarator.lstrip().startswith("*") else widths[kind]
        alignment = max(alignment, width)
        offset = (offset + width - 1) // width * width
        fields.append((declarator.lstrip("* \t"), offset, line))
        offset += width * (array_counts[count] if count else 1)
    return (offset + alignment - 1) // alignment * alignment, fields


def audit_retail(game):
    paths = {name: game / relative for name, relative in {
        "engine": "bin/engine.dll", "materialsystem": "bin/materialsystem.dll",
        "studiorender": "bin/studiorender.dll",
        "client": "left4dead2/bin/client.dll", "l4n": "bin/left4neko.dll", "vstdlib": "bin/vstdlib.dll",
    }.items()}
    images = {name: pefile.PE(str(path), fast_load=True) for name, path in paths.items()}

    updated_l4n = images["l4n"].get_data(0x10D8B6,3) == bytes.fromhex("c74618")

    def require(image, rva, expected):
        data = images[image].get_data(rva, len(expected))
        if data != expected:
            raise ValueError(f"{paths[image]} RVA {rva:#x}: expected {expected.hex()}, got {data.hex()}")

    def pointer(image, rva, target):
        require(image, rva, struct.pack("<I", images[image].OPTIONAL_HEADER.ImageBase + target))

    def call(image, rva, target):
        require(image, rva, b"\xe8" + struct.pack("<i", target - (rva + 5)))

    def slot(image, table, index, target, label):
        pointer(image, table + index * 4, target)
        print(f"{label} = {index} (retail {image}.dll RVA 0x{target:X})")

    for name, path in paths.items():
        print(f"{path} SHA-256 {sha256(images[name].__data__).hexdigest()}")
        if images[name].FILE_HEADER.Machine != 0x014C:
            raise ValueError(f"{path}: expected an x86 module")

    # Validate the retail networkable ABI independently of the shared C enum.
    # The 2026-12-18 crash dumps identify the first networkable as CTerrorPlayer.
    slot("client", 0x564B60, 0, 0xB8D50, "ENTS_GetClientNetworkable")
    for label, table, getter, descriptor, class_name in (
        ("CTerrorPlayer",         0x5B63AC, 0x251AE0, 0x6E6B9C, 0x5B8274),
        ("CTerrorGameRulesProxy", 0x5BE5A4, 0x27B370, 0x6E85BC, 0x5BE9F0),
        ("Witch",                 0x60C53C, 0x317A00, 0x6F4CA4, 0x57BB40),
        ("Infected",              0x60BB44, 0x313610, 0x6F4B10, 0x57BB50),
    ):
        slot("client", table, 1, getter, label + "::GetClientClass")
        # mov eax, address of ClientClass; ret (zero arguments)
        require("client", getter, b"\xb8")
        pointer("client", getter + 1, descriptor)
        require("client", getter + 5, b"\xc3")
        pointer("client", descriptor + 8, class_name)
        require("client", class_name, label.encode("ascii") + b"\0")
    print("PASS networkable ABI: 4 retail getters return the expected class without stack arguments")

    slot("engine", 0x34FF2C, 5, 0x1E80, "SOUND_EmitSound")
    require("engine", 0x1B24, bytes.fromhex("8b7d088b078b500c8bcf33f6ffd289450885c0"))
    require("engine", 0x1B40, bytes.fromhex("8b078b5010568bcfffd26aff8bd8e81d"))
    slot("engine", 0x34FF2C, 6, 0x1520, "EmitSound attenuation")
    require("engine", 0x1F16, bytes.fromhex("c23800"))
    # mov eax,[ecx]; push edx; mov eax,[eax+5*4]; ... call eax; leave frame; ret 56
    require("engine", 0x1569, bytes.fromhex(
        "8b01528b55208b401452f30f2cd0528b551451d91c24528b5510528b550c528b550852ffd05dc23800"))
    require("engine", 0x35A7B4, b"VEngineClient013\0")
    require("engine", 0x33A020, b"\x68")
    pointer("engine", 0x33A021, 0x35A7B4)
    require("engine", 0x33A025, b"\x68")
    pointer("engine", 0x33A026, 0x5CB80)
    require("engine", 0x5CB80, b"\xb8")
    pointer("engine", 0x5CB81, 0x425504)
    require("engine", 0x5CB85, b"\xc3")
    pointer("engine", 0x425504, 0x359DEC)
    slot("engine", 0x359DEC, 19, 0x5D130, "VEngineClient013::GetViewAngles")
    slot("engine", 0x359DEC, 20, 0x5D160, "VEngineClient013::SetViewAngles")
    for epilogue in (0x5D15B, 0x5D21B, 0x5D286):
        require("engine", epilogue, bytes.fromhex("c20400"))
    print("VEngineClient013 vtable RVA 0x359DEC; GetViewAngles and both SetViewAngles exits use ret 4.")

    require("engine", 0x3904C4, b"VModelInfoClient004\0")
    pointer("engine", 0x343A91, 0x3904C4)
    pointer("engine", 0x343A96, 0x1B09A0)
    pointer("engine", 0x1B09A1, 0x432248)
    pointer("engine", 0x432248, 0x390324)
    slot("engine", 0x390324, 17, 0x1B00C0, "VModelInfoClient004::GetModelMaterialCount")
    slot("engine", 0x390324, 18, 0x1B00E0, "VModelInfoClient004::GetModelMaterials")
    slot("engine", 0x390324, 2, 0x1B0490, "VModelInfoClient004::GetModelIndex")
    slot("engine", 0x390324, 30, 0x1B03B0, "VModelInfoClient004::GetStudiomodel")
    call("engine", 0x1B00CF, 0xEC880)
    require("engine", 0xEC88A, bytes.fromhex("8b8310010000 48 7407 33c0"))
    call("engine", 0x1B00F3, 0xE64A0)
    print("GetModelMaterialCount returns zero for studio model type 3; GetModelMaterials has a studio branch.")

    # Phase 1 l4n_audio_cvar_abi_audit.md, verified against the retail images.
    require("vstdlib", 0x20410, b"VEngineCvar007\0")
    pointer("vstdlib", 0x1F501, 0x20410)
    pointer("vstdlib", 0x1F506, 0x1FB0)
    pointer("vstdlib", 0x1FB1, 0x2C0D0)
    pointer("vstdlib", 0x1F4E1, 0x2C0D0)
    call("vstdlib", 0x1F4E5, 0x7B20)
    pointer("vstdlib", 0x7B28, 0x207AC)
    slot("vstdlib", 0x207AC, 12, 0x20B0, "VEngineCvar007::FindVar")
    require("vstdlib", 0x20D3, bytes.fromhex("0fb6c0 f7d8 1bc0 f7d0 23c6"))
    require("vstdlib", 0x20E0, bytes.fromhex("c20400"))
    slot("vstdlib", 0x207AC, 14, 0x2130, "VEngineCvar007::FindCommand")
    slot("vstdlib", 0x21390, 1, 0xFE60, "IConVar::SetValue(int)")
    slot("vstdlib", 0x21390, 2, 0xFE40, "IConVar::SetValue(float)")
    require("vstdlib", 0xFE63, bytes.fromhex("8b4904 8b01 8b4038"))
    require("vstdlib", 0xFE43, bytes.fromhex("8b4904 d94508 8b01 8b5034"))
    require("vstdlib", 0xF7F3, bytes.fromhex("8b411c"))
    require("vstdlib", 0xFB8E, bytes.fromhex("f30f11462c 894630"))
    require("l4n", (0x10D8B6 if updated_l4n else 0xFE894), bytes.fromhex("c74618"))
    pointer("l4n", (0x10D8B9 if updated_l4n else 0xFE897), (0x1BE488 if updated_l4n else 0x198FE4))
    slot("l4n", (0x1BE488 if updated_l4n else 0x198FE4), 1, (0x10E210 if updated_l4n else 0xFEDE0), "L4N IConVar::SetValue(int)")
    slot("l4n", (0x1BE488 if updated_l4n else 0x198FE4), 2, (0x10E220 if updated_l4n else 0xFEDF0), "L4N IConVar::SetValue(float)")
    slot("engine", 0x34FF2C, 12, 0x15F0, "IEngineSoundClient003::EmitAmbientSound")
    require("engine", 0x16D1, bytes.fromhex("c21400"))

    require("materialsystem", 0x9CCD8, b"VMaterialSystem080\0")
    pointer("materialsystem", 0x97561, 0x9CCD8)
    pointer("materialsystem", 0x97566, 0xBDA0)
    pointer("materialsystem", 0xBDA1, 0xFC278)
    pointer("materialsystem", 0x1828D, 0x9C824)
    slot("materialsystem", 0x9C824, 71, 0x18FC0, "VMaterialSystem080::FindMaterial")
    call("materialsystem", 0x193F6, 0x18FC0)
    require("materialsystem", 0x192F4, bytes.fromhex("c21000"))
    for table, name, get_name, find_var in ((0x99DCC, "CMaterial", 0x4140, 0x4510),
                                           (0x99AAC, "CMaterial_QueueFriendly", 0x7850, 0x7A70)):
        slot("materialsystem", table, 0, get_name, f"{name}::GetName")
        slot("materialsystem", table, 11, find_var, f"{name}::FindVar")
    require("materialsystem", 0x45B8, bytes.fromhex("c20c00"))
    slot("materialsystem", 0x9D274, 3, 0x1B650, "IMaterialVar::SetFloatValue(float)")
    slot("materialsystem", 0x9D274, 10, 0x1BE90, "IMaterialVar::SetVecValue(float,float,float)")
    require("materialsystem", 0x1BEAA, bytes.fromhex("f30f104510 6a03"))
    require("materialsystem", 0x1BECA, bytes.fromhex("c20c00"))
    require("materialsystem", 0x1BE85, bytes.fromhex("c20800"))

    slot("client", 0x5C0FA4, 9, 0x2889E0, "C_TerrorViewModel IClientRenderable::DrawModel")
    require("client", 0x288A9B, bytes.fromhex("8b87980c0000"))
    require("client", 0x288B41, bytes.fromhex("8d8f980c0000"))
    call("client", 0x288B47, 0x287F70)
    slot("client", 0x5C0FA4, 13, 0x3C380, "C_TerrorViewModel IClientRenderable::SetupBones")
    require("client", 0x3CC00, bytes.fromhex("c21000"))
    require("client", 0x184B, bytes.fromhex("8b0d"))
    pointer("client", 0x184D, 0x6C49A8)
    require("client", 0x1851, bytes.fromhex("f30f10410c"))
    slot("client", 0x5C0FA4, 33, 0x22D30, "C_TerrorViewModel IClientRenderable::LookupAttachment")
    call("client", 0x22D38, 0x30A20)
    call("client", 0x30A62, 0x343080)
    require("client", 0x30A6A, bytes.fromhex("40 5e 5d c20400"))
    pointer("client", 0x6D7D14 + 5 * 4, 0x579500)
    require("client", 0x579500, b"follow_attachment\0")
    pointer("client", 0x6D7D14 + 4 * 4, 0x5794EC)
    require("client", 0x5794EC, b"start_at_attachment\0")
    require("client", 0x301ADF, bytes.fromhex("6a05"))
    require("client", 0x301AE6, bytes.fromhex("8d8ea8020000"))
    call("client", 0x301AEF, 0x152290)
    call("client", 0x1522E6, 0x1520D0)
    require("client", 0x1522EE, bytes.fromhex("c21c00"))
    require("client", 0x151D89, bytes.fromhex("b90c000000 8bf2 f3a5"))
    call("client", 0x15249F, 0x151FC0)
    require("client", 0x1524A4, bytes.fromhex("6a00 6a01 6a00"))
    call("client", 0x1524B6, 0x15B7F0)
    require("client", 0x1524C1, bytes.fromhex("c20400"))
    print("ParticleProp=0x2A8; Create RVA 0x152290 returns an effect pointer, ret 0x1C; "
          "StopEmissionAndDestroyImmediately RVA 0x152450, ret 4; follow_attachment=5.")

    slot("client", 0x5A1B64, 19, 0xC3F00, "ClientModeShared::OverrideView")
    require("client", 0x655FF, bytes.fromhex("68 a4 11 00 00 68"))
    pointer("client", 0x65605, 0x547EC4)
    require("client", 0x547EC4, b"m_Local\0")
    require("client", 0x651FC, bytes.fromhex("6a 60 68"))
    pointer("client", 0x651FF, 0x547DB0)
    require("client", 0x547DB0, b"m_vecPunchAngle\0")
    require("client", 0x0208F1, bytes.fromhex("f3 0f 58 86 04 12 00 00"))
    print("C_BasePlayer::m_Local = 0x11A4; m_vecPunchAngle = 0x60 in CPlayerLocalData; "
          "client.dll RVA 0x0208F1 adds pitch from +0x1204 at 1.0x.")
    require("client", 0x1BAAA6, bytes.fromhex("8b424c 57 ffd0 8d4b34 8d4348 51 50 8d7b3c"))
    require("client", 0x1BBCDC, bytes.fromhex("8d4648 50 8d463c 50 ffd2"))
    slot("client", 0x5B649C, 311, 0x64960, "C_TerrorPlayer::GetPunchAngle")
    require("client", 0x64960, bytes.fromhex("8d 81 04 12 00 00 c3"))
    call("client", 0x25E2F6, 0x252B10)
    require("client", 0x252B10, bytes.fromhex("56 8b f1 8b 06 8b 90 dc 04 00 00 57 ff d2"))
    require("client", 0x252B5F - 2, bytes.fromhex("5e c3"))
    slot("client", 0x5C105C, 214, 0x6ACE0, "C_TerrorViewModel::FormatViewModelAttachment")
    require("client", 0x2F8F2, bytes.fromhex("8b 17 8b 92 58 03 00 00 8d 45 cc 50 56 8b cf ff d2"))
    slot("client", 0x5C105C, 222, 0x289000, "C_TerrorViewModel::CalcViewModelView")
    call("client", 0x2890FB, 0x42C00)
    call("client", 0x289106, 0x42CE0)
    require("client", 0x42C0E, bytes.fromhex("0f2e86a0000000"))
    require("client", 0x42CEE, bytes.fromhex("0f2e86c4000000"))
    print("CViewSetup fov/origin/angles = 0x34/0x3C/0x48; local origin/angles = 0xA0/0xC4; "
          "both setters perform retail transform invalidation.")

    # C_BaseAnimatingOverlay and C_AnimationLayer in the retail viewmodel.
    for rva, instruction in (
        (0x03D626, "8b 89 58 09 00 00"),  # Overlay array pointer.
        (0x03D62C, "8d 04 c0 8d 04 81"),  # Array index * 9 * 4.
        (0x03D320, "8b 81 64 09 00 00"),  # Overlay count.
        (0x03D12D, "8b 46 08"),  # Read order.
        (0x03D149, "89 7e 08"),  # Write order.
        (0x03D47D, "89 7e 0c"),  # Sequence.
        (0x03D2A1, "f3 0f 11 46 14"),  # Weight.
        (0x03D4CC, "f3 0f 11 46 1c"),  # Cycle.
        (0x03D466, "8b 4e 20"),  # Owner.
        (0x023084, "6a 0f"),  # Unused order.
        (0x022BBF, "68 b4 0b 00 00"),  # Layer sequence RecvProp offset.
        (0x30C33D, "c7 86 84 09 00 00 00 00 00 00"),  # C_TerrorGun::Reload zeroes m_iClip1.
    ):
        require("client", rva, bytes.fromhex(instruction))
    require("client", 0x53F900, b"m_nLayerSequence\0")
    print("Retail m_AnimOverlay and C_AnimationLayer layout verified; "
          "DT_BaseViewModel.m_nLayerSequence = 0xBB4; "
          "C_TerrorGun::Reload zeroes m_iClip1 (+0x984) at RVA 0x30C33D.")

    # This retail datamap entry stores a name VA, entity offset, then the
    # packed uint16 count/flags pair at +8 (flags are the upper halfword).
    for name, entry, name_rva, offset, flags in (
        ("m_nBody",          0x6BDA60, 0x53F8A8, 0x668, 0x0180),
        ("m_nSequence",      0x6BDA9C, 0x53DA50, 0x8A4, 0x0100),
        ("m_nLayerSequence", 0x6BDC40, 0x53F900, 0xBB4, 0x0100),
    ):
        require("client", name_rva, name.encode("ascii") + b"\0")
        pointer("client", entry, name_rva)
        require("client", entry + 4, struct.pack("<IHH", offset, 1, flags))
        print(f"C_BaseViewModel prediction {name} (+{offset:#x}): flags {flags:#06x} "
              f"at RVA {entry:#x}+8 (packed count/flags)")
    print("Only m_nBody has FTYPEDESC_NOERRORCHECK (0x0080); "
          "all three have FTYPEDESC_INSENDTABLE (0x0100).")

    # OnDataChanged receives the networkable subobject (entity +8). It reads
    # [edi+0xBAC] = [entity+0xBB4] and compares the cached layer sequence at
    # [edi+0xBE0]. Equal layer sequence/cycle/selector skips reconstruction;
    # the cache is refreshed only on the changed-state path.
    require("client", 0x6BFD0, bytes.fromhex("55 8b ec 83 ec 14 53 56 57 8b f9 8d 5f f8"))
    require("client", 0x6C036, bytes.fromhex(
        "8b 8f ac 0b 00 00 39 8f e0 0b 00 00 75 27 "
        "f3 0f 10 87 e8 0b 00 00 0f 2e 87 b4 0b 00 00 9f f6 c4 44 7a 12 "
        "8b 97 e4 0b 00 00 3b 97 b0 0b 00 00 0f 84 45 03 00 00"))
    require("client", 0x6C07F, bytes.fromhex("89 8f e0 0b 00 00 89 87 e4 0b 00 00"))
    print("C_TerrorViewModel::OnDataChanged RVA 0x6C036: m_nOldLayerSequence compare/cache and "
          "unchanged-state skip verified; an overlay-only edit leaves these inputs untouched.")

    require("l4n", (0x1AF230 if updated_l4n else 0x18AC60), b"l4n/particles/*.pcf\0")
    require("l4n", (0x1AF248 if updated_l4n else 0x18AC78), b"{}l4n/particles/{}\0")
    require("l4n", (0x1AF7D8 if updated_l4n else 0x18B1F8), b"particles/particles_manifest.txt\0")
    pointer("l4n", (0x5E0AB if updated_l4n else 0x5BFDB), (0x1AF230 if updated_l4n else 0x18AC60))
    pointer("l4n", (0x5E0F9 if updated_l4n else 0x5C029), (0x1AF248 if updated_l4n else 0x18AC78))
    pointer("l4n", (0x61462 if updated_l4n else 0x5F712), (0x1AF7D8 if updated_l4n else 0x18B1F8))
    call("l4n", (0x61466 if updated_l4n else 0x5F716), (0x5DE30 if updated_l4n else 0x5BD60))
    print("L4N enumerates l4n/particles/*.pcf on GAME and merges the entries into its particle manifest.")

    require("engine", 0x373D48, b"VEngineModel016\0")
    pointer("engine", 0x33C981, 0x373D48)
    pointer("engine", 0x33C986, 0xD4660)
    pointer("engine", 0xD4661, 0x604248)
    pointer("engine", 0xDCA31, 0x373864)
    slot("engine", 0x373864, 1, 0xD4830, "CModelRender::ForcedMaterialOverride")
    require("engine", 0xD48AF, bytes.fromhex("5d c20800"))
    slot("engine", 0x373864, 18, 0xDA040, "CModelRender::DrawModelSetup")
    require("engine", 0xDA077, bytes.fromhex("8b4f18 894e08"))
    require("engine", 0xDA0E7, bytes.fromhex("f6472c01"))
    slot("engine", 0x373864, 19, 0xE0600, "VEngineModel016::DrawModelExecute")
    require("studiorender", 0x7F6DC, b"VStudioRender026\0")
    slot("studiorender", 0x7F03C, 43, 0x6A5E0, "VStudioRender026::DrawModelArray2")
    slot("studiorender", 0x7F03C, 44, 0x6A3E0, "VStudioRender026::DrawModelArray")
    require("studiorender", 0x6A577, bytes.fromhex("5d c2 14 00"))
    # mov esi,[eax+0xc] (hwdata); mov esi,[esi+8]; mov eax,[eax+8] (studiohdr)
    require("studiorender", 0x60C81, bytes.fromhex("8b700c 8b7608 8b4008"))
    require("studiorender", 0x6A7EB, bytes.fromhex("5d c2 14 00"))
    require("engine", 0xE0624, bytes.fromhex("8b472c 898dc4fdffff 8bc8 8bd0 c1e91e c1ea1c"))
    require("engine", 0xE0658, bytes.fromhex("8b471c"))
    require("engine", 0xE0716, bytes.fromhex("8b4e08"))
    require("engine", 0xE0A5F, bytes.fromhex("8b06"))
    require("engine", 0xE0BFE, bytes.fromhex("c20c00"))
    require("engine", 0x107700, bytes.fromhex(
        "50 6a00 8bcf ffd2 8b07 8b5078 8d8d3cffffff 51 6a01 8bcf ffd2"))

    slot("client", 0x5C0FA4, 34, 0x22D50, "C_TerrorViewModel::GetAttachment(int, matrix3x4_t&)")
    require("client", 0x22D64, bytes.fromhex("c20800"))

    slot("materialsystem", 0x9C824, 96, 0xD960, "VMaterialSystem080::GetRenderContext")
    require("materialsystem", 0xD987, bytes.fromhex("8b06 8b10 8bce ffd2 5f 8bc6 5e c3"))
    for table, name, flush, matrix, queue in (
        (0x9EB6C, "CMatRenderContext", 0x29370, 0x2DDE0, 0x22990),
        (0x9BF9C, "CMatQueuedRenderContext", 0x16C70, 0x2CE50, 0x23CD0),
    ):
        for index, target, method in (
            (0, 0x150D0, "AddRef"), (1, 0x150E0, "Release"), (4, flush, "Flush"),
            (30, matrix, "GetMatrix(VMatrix*)"), (142, queue, "GetCallQueue"),
        ):
            slot("materialsystem", table, index, target, f"{name}::{method}")
    # Retail omits the SDK reset/goal/turn-on trio after camera vectors.
    # Verify the Vector return buffer on immediate and queued contexts.
    for table, setter, getter in ((0x9EB6C,0x29D00,0x2AE00),(0x9BF9C,0x17FB0,0x14B60)):
        slot("materialsystem", table, 145, setter, "SetToneMappingScaleLinear")
        slot("materialsystem", table, 146, getter, "GetToneMappingScaleLinear")
    require("materialsystem",0x2AE38,bytes.fromhex("8b8eac010000 8b96b0010000 8908 8b8eb4010000 895004 894808 5e 5d c20400"))
    require("materialsystem",0x14B60,bytes.fromhex("55 8bec 8b91ac010000 8b4508 8910 8b91b0010000 8b89b4010000 895004 894808 5d c20400"))
    require("materialsystem", 0x150D0, bytes.fromhex("83c108 b801000000 f00fc101 40 c3"))
    require("materialsystem", 0x150E0, bytes.fromhex("56 8d7104 8d4e04 83c8ff f00fc101 48"))
    require("materialsystem", 0x29370, bytes.fromhex("c20400"))
    require("materialsystem", 0x16C8F, bytes.fromhex("c20400"))
    require("materialsystem", 0x2DDF4, bytes.fromhex("8b4d0c 8d0480 8d54865c"))
    require("materialsystem", 0x2CE71, bytes.fromhex("c20800"))
    require("materialsystem", 0x22990, bytes.fromhex("33c0 c3"))
    require("materialsystem", 0x23CD0, bytes.fromhex("8d81a4020000 c3"))

    slot("materialsystem", 0x9A9F8, 0, 0x10600, "ICallQueue::QueueFunctorInternal")
    require("materialsystem", 0x10604, bytes.fromhex("8b7508 8b06 8b10 57 8bf9 8bce ffd2"))
    call("materialsystem", 0x10619, 0x5330)
    require("materialsystem", 0x1061E, bytes.fromhex("8b06 8b5004 8bce ffd2 5f 5e 5d c20400"))
    require("materialsystem", 0x2427C, bytes.fromhex("8b420c 8bcf ffd0 8b17 8b4204 8bcf ffd0"))
    for index, target, name in (
        (0, 0x6350, "AddRef"), (1, 0x6360, "Release"),
        (2, 0x15770, "Dtor"), (3, 0x15190, "Invoke"),
    ):
        slot("materialsystem", 0x9C360, index, target, f"CFunctor::{name}")
    require("materialsystem", 0x6350, bytes.fromhex("ff410c 8b410c c3"))
    require("materialsystem", 0x6360, bytes.fromhex("83c108 ff4904 8b4104 750a 8b01 8b10 6a00 ffd2"))


def audit_d3d9():
    # Reset is a COM ABI slot. The driver supplies its implementation at runtime.
    path = PROJECT / "tools/zig-windows-x86_64-0.14.0/lib/libc/include/any-windows-any/d3d9.h"
    declaration = read_source(path).split("DECLARE_INTERFACE_(IDirect3DDevice9,IUnknown)", 1)[1]
    methods = re.findall(r"STDMETHOD(?:_\([^,]+,\s*|\()\s*(\w+)\)", declaration.split("};", 1)[0])
    reset = methods.index("Reset")
    print(f"D3D9_Reset = {reset} (Zig 0.14.0 d3d9.h, also checked with C offsetof)")
    return reset


def audit_viewmodel():
    sys.path.insert(0, str(Path.home() / ".codex/skills/l4d2-model-port/scripts"))
    from vpk import Vpk

    def relative_name(data, offset, field=0):
        start = offset + struct.unpack_from("<i", data, offset + field)[0]
        return data[start:data.index(0, start)].decode("ascii")

    def sequence_table(data):
        assert data[:8] == b"IDST\x31\0\0\0"
        count, base = struct.unpack_from("<2i", data, 188)
        return [(relative_name(data, pos, 4), relative_name(data, pos, 8))
                for pos in range(base, base + 212 * count, 212)]

    path = PROJECT / "stage4/work/v0.21.5/flatline_toptier_ak47.vpk"
    member = "models/v_models/v_rifle_ak47.mdl"
    mdl = Vpk(path).read(member)
    table = sequence_table(mdl)
    stock = sequence_table(Vpk(GAME / "update/pak01_dir.vpk").read(member))
    assert len(stock) == 23 and table[:23] == stock, table[:23]
    expected = [name for name, _ in stock] + [f"vent_layer_{i}" for i in range(14)] + (
        "fidget ads_idle ads_fire reload_tac reload_tac_layer fire_var1 fire_var1_layer "
        "fire_var2 fire_var2_layer ads_fire_layer").split()
    assert [name for name, _ in table] == expected, table
    ads = read_source(ROOT / "src/ads_state.h")
    vent = read_source(ROOT / "src/vent_anim_data.h")
    constants = re.findall(r"\bVM_SEQ_(\w+)\s*=\s*(\d+)\b", vent)
    wanted = {expected[i].upper(): str(i) for i in (2, *range(5, 11), *range(38, 47))}
    assert len(constants) == 16 and dict(constants) == wanted, constants
    for name in wanted:
        assert re.search(rf"\bADS_VM_{name}\s*=\s*VM_SEQ_{name}\b", ads), name
    count, base = struct.unpack_from("<2i", mdl, 300)
    assert count == 14 and all(relative_name(mdl, base+20*i) == f"vent_{i}" for i in range(count))
    print(f"{path} viewmodel SHA-256 {sha256(mdl).hexdigest()}: 47 slots, 23/23 stock activities and names, "
          "16 VM/ADS pairs and 14 pose indices match")
    (length,) = struct.unpack_from("<i", mdl, 76)
    numbones, boneindex = struct.unpack_from("<2i", mdl, 156)
    count, base = struct.unpack_from("<2i", mdl, 240)
    assert 0 < numbones <= 256 and 0 < count <= 128 and 248 <= base <= base + 92 * count <= length <= len(mdl)
    assert 63 < numbones and 164 <= boneindex <= boneindex + numbones * 216 <= length

    def bone_info(i):
        offset = boneindex + i * 216
        nameindex, parent = struct.unpack_from("<2i", mdl, offset)
        assert 0 < nameindex < length - offset, (i, nameindex)
        start = offset + nameindex
        return mdl[start:mdl.index(0, start, length)].decode("ascii"), parent

    assert bone_info(0) == ("ValveBiped.ValveBiped", -1)
    assert bone_info(63) == ("def_c_base", -1)
    attachments = {}
    for i in range(count):
        offset = base + 92 * i
        start = offset + struct.unpack_from("<i", mdl, offset)[0]
        name = mdl[start:mdl.index(0, start)].decode("ascii")
        if name.startswith(("evo_", "fx_")):
            (bone,) = struct.unpack_from("<i", mdl, offset + 8)
            assert 0 <= bone < numbones, (name, bone)
            if name == "evo_core":
                assert bone == 63
            attachments[name] = i + 1
    expected_fx = {"evo_core", "fx_l_hex_01", "fx_r_hex_01", "fx_l_hex_02", "fx_r_hex_02",
                   "fx_l_hex_04", "fx_r_hex_04", "fx_l_top_01", "fx_r_top_01",
                   "fx_l_top_02", "fx_r_top_02", "fx_l_top_03", "fx_r_top_03"}
    native = "muzzle_flash attach_muzzle muzzlesmoke forwardnode fowardnode flashlight shell attach_camera camera".split()
    assert count == 22 and [relative_name(mdl, base + 92*i) for i in range(9)] == native
    assert set(attachments) == expected_fx, attachments
    print(f"Packed viewmodel attachment indices ({len(attachments)}): {attachments}")
    print(f"Packed viewmodel bone table: count={numbones} index={boneindex} stride=216; evo_core uses def_c_base (63)")


def main():
    parser = ArgumentParser()
    parser.add_argument("--l4n-header", type=Path, default=L4N_HEADER)
    parser.add_argument("--game", type=Path, default=GAME)
    parser.add_argument("--check", type=Path, help="Compare the derived values with the C header")
    args = parser.parse_args()
    headers = {p.name: read_source(p) for p in (ROOT / "sdk").glob("*.h")}
    l4n = read_source(args.l4n_header)
    slots = {}

    # hl2sdk/l4d2 public/dt_common.h:104-110: SendPropType starts at zero.
    # Keep the ordinal sequence, including entries not mirrored by the plugin.
    prop_types = ("INT", "FLOAT", "VECTOR", "VECTORXY", "STRING", "ARRAY", "DATATABLE")
    for value, kind in enumerate(prop_types):
        if kind in {"INT", "FLOAT", "VECTOR", "ARRAY", "DATATABLE"}:
            name = f"SDK_DPT_{kind}"
            slots[name] = value
            print(f"{name} = {value} (dt_common.h:{104 + value}, SendPropType)")

    def report(prefix, methods, wanted=(), filename="", indices=None):
        counts = {}
        for slot, (name, line) in enumerate(methods):
            key = "Dtor" if name.startswith("~") else name
            if key == "SetVecValue":
                key += ("_Array", "_2", "_3", "_4")[counts.get(name, 0)]
            counts[name] = counts.get(name, 0) + 1
            if not wanted or key in wanted:
                slot = indices.get(key, slot) if indices else slot
                symbol = f"{prefix}_{key}"
                slots[symbol] = slot
                print(f"{symbol} = {slot} ({filename}:{line})")

    report("L4N", virtuals(l4n, "IL4NPluginV1") + virtuals(l4n, "IL4NPlugin"), filename="l4n_plugin.h")
    events = headers["igameevents.h"]
    report("EVENT", virtuals(events, "IGameEvent"), ("GetName", "GetBool", "GetInt", "GetString"), "igameevents.h")
    report("LISTENER", virtuals(events, "IGameEventListener2"), filename="igameevents.h")
    # tier1/interface.h:59-63 declares only a virtual destructor, overridden by the manager.
    manager = overrides([("~IBaseInterface", 62)], virtuals(events, "IGameEventManager2"))
    report("EVENTS", manager, ("AddListener", "FindListener", "RemoveListener"), "igameevents.h")

    cdll = headers["cdll_int.h"]
    engine = virtuals(cdll, "IVEngineClient")
    report("ENGINE", engine, ("GetPlayerInfo", "GetPlayerForUserID", "GetLocalPlayer", "GetViewAngles",
                             "SetViewAngles", "IsInGame", "IsConnected", "GetLevelName"), "cdll_int.h")
    client = virtuals(cdll, "IBaseClientDLL")
    report("CLIENT015", client, ("GetAllClasses",), "cdll_int.h")

    report("ENTS", virtuals(headers["icliententitylist.h"], "IClientEntityList"),
           ("GetClientNetworkable", "GetClientEntity", "GetClientEntityFromHandle"), "icliententitylist.h")
    model = headers["ivmodelinfo.h"]
    report("MODEL", virtuals(model, "IVModelInfo") + virtuals(model, "IVModelInfoClient"),
           ("GetModel", "GetModelIndex", "GetModelName", "GetModelMaterialCount", "GetModelMaterials", "GetStudiomodel"), "ivmodelinfo.h")

    # IAppSystem.h:40-49 declares these five slots, with no virtual destructor.
    app = [(method, line) for method, line in zip(("Connect", "Disconnect", "QueryInterface", "Init", "Shutdown"),
                                                 (40, 41, 45, 48, 49))]
    material_system = overrides(app, virtuals(headers["imaterialsystem.h"], "IMaterialSystem"))
    report("MATSYS079", material_system, ("FindMaterial",), "imaterialsystem.h")
    report("MAT", virtuals(headers["imaterial.h"], "IMaterial"), ("GetName", "FindVar"), "imaterial.h")
    report("SOUND", virtuals(headers["IEngineSound.h"], "IEngineSound"),
           ("PrecacheSound", "EmitAmbientSound"), "IEngineSound.h")
    report("MATVAR", virtuals(headers["imaterialvar.h"], "IMaterialVar"), ("SetFloatValue",), "imaterialvar.h")
    report("MATVAR_SDK", virtuals(headers["imaterialvar.h"], "IMaterialVar"),
           ("SetVecValue_Array", "SetVecValue_2", "SetVecValue_3", "SetVecValue_4"),
           "imaterialvar.h")

    layouts = {}
    for name, filename in (("player_info_s", "cdll_int.h"), ("ClientClass", "client_class.h"),
                           ("RecvProp", "dt_recv.h"), ("RecvTable", "dt_recv.h")):
        size, fields = layout(headers[filename], name)
        layouts[name] = (size, fields)
        print(f"{name} size = {size}")
        for field, offset, line in fields:
            print(f"  {field} = {offset} ({filename}:{line})")

    audit_retail(args.game)
    audit_viewmodel()
    retail = {
        "NETWORKABLE_GetClientClass": 1,
        "SOUND_EmitSound": 5,
        "FILTER_GetRecipientCount": 3,
        "FILTER_GetRecipientIndex": 4,
        "CLIENT016_HudProcessInput": 9,
        "ENGINEVGUI_IsGameUIVisible": 2,
        "CLIENTMODE_OverrideView": 19,
        "VIEWSETUP_FOV_OFFSET": 0x34,
        "VIEWSETUP_ORIGIN_OFFSET": 0x3C,
        "VIEWSETUP_ANGLES_OFFSET": 0x48,
        "PLAYER_GetPunchAngle": 311,
        "CLIENT_GET_FINAL_AIM_START_RVA": 0x252B10,
        "CLIENT_GET_FINAL_AIM_END_RVA": 0x252B5F,
        "PVM_FormatViewModelAttachment": 214,
        "PVM_CalcViewModelView": 222,
        "VM_LOCAL_ORIGIN_OFFSET": 0xA0,
        "VM_LOCAL_ANGLES_OFFSET": 0xC4,
        "VM_ARMS_HANDLE_OFFSET": 0xC9C,
        "VM_ANIM_OVERLAY_PTR_OFFSET": 0x958,
        "VM_ANIM_OVERLAY_COUNT_OFFSET": 0x964,
        "ANIM_LAYER_STRIDE": 0x24,
        "ANIM_LAYER_ORDER_OFFSET": 0x08,
        "ANIM_LAYER_SEQUENCE_OFFSET": 0x0C,
        "ANIM_LAYER_WEIGHT_OFFSET": 0x14,
        "ANIM_LAYER_CYCLE_OFFSET": 0x1C,
        "ANIM_LAYER_OWNER_OFFSET": 0x20,
        "ANIM_LAYER_MAX_ORDER": 15,
        "RENDERABLE_SetupBones": 13,
        "RENDERABLE_LookupAttachment": 33,
        "RENDERABLE_GetAttachmentMatrix": 34,
        "BONE_USED_BY_ANYTHING": 0x7FF00,
        "CLIENT_GPGLOBALS_RVA": 0x6C49A8,
        "GLOBALVARS_CURTIME_OFFSET": 0x0C,
        "MODELRENDER_ForcedMaterialOverride": 1,
        "MODELRENDER_DrawModelExecute": 19,
        "STUDIORENDER_DrawModelArray2": 43,
        "STUDIORENDER_DrawModelArray": 44,
        "DME_STATE_STUDIOHDR_OFFSET": 0x00,
        "DME_STATE_RENDERABLE_OFFSET": 0x08,
        "DME_INFO_RENDERABLE_OFFSET": 0x18,
        "DME_INFO_MODEL_OFFSET": 0x1C,
        "DME_INFO_FLAGS_OFFSET": 0x2C,
        "STUDIOHDR_LENGTH_OFFSET": 76,
        "STUDIOHDR_NUMBONES_OFFSET": 156,
        "STUDIOHDR_BONEINDEX_OFFSET": 160,
        "STUDIOBONE_STRIDE": 216,
        "STUDIOBONE_PARENT_OFFSET": 4,
        "STUDIOHDR_NUMATTACH_OFFSET": 240,
        "STUDIOHDR_ATTACHINDEX_OFFSET": 244,
        "STUDIOATTACH_STRIDE": 92,
        "STUDIOATTACH_BONE_OFFSET": 8,
        "STUDIOATTACH_LOCAL_OFFSET": 12,
        "STUDIO_RENDER_FLAG": 0x1,
        "STUDIO_SKIP_DEPTH_MASK": (1 << 30) | (1 << 28),
        "MATSYS080_GetRenderContext": 96,
        "MATCTX_AddRef": 0,
        "MATCTX_Release": 1,
        "MATCTX_Flush": 4,
        "MATCTX_GetMatrix_VMatrix": 30,
        "MATCTX_GetCallQueue": 142,
        "MATCTX_GetToneMappingScaleLinear": 146,
        "MATERIAL_VIEW": 0,
        "MATERIAL_PROJECTION": 1,
        "CALLQUEUE_QueueFunctorInternal": 0,
        "FUNCTOR_AddRef": 0,
        "FUNCTOR_Release": 1,
        "FUNCTOR_Dtor": 2,
        "FUNCTOR_Invoke": 3,
        "D3D9_Reset": audit_d3d9(),
        "PATTACH_POINT_FOLLOW": 5,
        "MATSYS080_FindMaterial": 71,
        "MATVAR_SetVecValue_3": 10,
        "CVAR_FindVar": 12,
        "CONVAR_PARENT_OFFSET": 0x1C,
        "CONVAR_ICONVAR_OFFSET": 0x18,
        "CONVAR_FLOAT_OFFSET": 0x2C,
        "CONVAR_INT_OFFSET": 0x30,
        "ICONVAR_SetValue_Int": 1,
        "ICONVAR_SetValue_Float": 2,
    }
    if args.check:
        mirror = read_source(args.check)
        for name, value in slots.items():
            if not re.search(rf"\b{name}\s*=\s*{value}\b", mirror):
                raise SystemExit(f"{args.check}: expected {name} = {value}")
        for name, value in retail.items():
            match = re.search(rf"\b{name}\s*=\s*(0[xX][0-9a-fA-F]+|[0-9]+)\s*,", mirror)
            if not match or int(match[1], 0) != value:
                raise SystemExit(f"{args.check}: expected {name} = {value:#x}")
            print(f"{name} = {value:#x} (retail ABI mirror)")
        for name, (size, fields) in layouts.items():
            for field, offset, _ in fields:
                if f"ABI_FIELD({name}, {field}, {offset});" not in mirror:
                    raise SystemExit(f"{args.check}: expected {name}.{field} at {offset}")
            if f"sizeof({name}) == {size}" not in mirror:
                raise SystemExit(f"{args.check}: expected sizeof({name}) == {size}")
        print("SDK mirror matches the declarations.")


if __name__ == "__main__":
    main()
