import argparse
import hashlib
import os
import tempfile
from pathlib import Path

from verify_stage1_kc import parse_adt_node


DESKTOP_26C60 = "3b2df38aad056551d33425bd9d5e813594fc1f423b932266712f5eb02f976231"
EARLY_RAMDISK = "de8d8a35751c0256568c8af39e77f916f3b2666d5ed0b81e2ade8e5a1034d179"


def desktop_payload(kernel, source=None):
    adt = Path(f"{kernel}.adt").read_bytes()
    root, end = parse_adt_node(adt)
    if end != len(adt):
        raise ValueError(f"{kernel}: ADT 长度不匹配")
    if root["props"]["model"].rstrip(b"\0") != b"Mac17,11":
        return
    memory = root["children"]["chosen"]["children"]["memory-map"]["props"]
    if "RAMDisk" in memory:
        return
    target = Path(f"{kernel}.trustcache")
    if target.is_symlink():
        raise ValueError(f"{target}: 不接受符号链接")
    current = hashlib.sha256(target.read_bytes()).hexdigest() if target.exists() else None
    if current == DESKTOP_26C60:
        return
    if source is None:
        raise ValueError(f"{target}: 与 26C60 桌面版本不匹配，请重新打包 KC 配套文件")
    if current not in (None, EARLY_RAMDISK):
        raise ValueError(f"{target}: 保留未知版本，不自动覆盖")
    contents = source.read_bytes()
    if hashlib.sha256(contents).hexdigest() != DESKTOP_26C60:
        raise ValueError(f"{source}: 与已验证的 26C60 桌面版本不匹配")
    if current:
        backup = target.with_suffix(".trustcache.pre-desktop")
        if not backup.exists():
            os.link(target, backup)
        if hashlib.sha256(backup.read_bytes()).hexdigest() != current:
            raise ValueError(f"{backup}: 已有备份与当前文件不一致")
    with tempfile.NamedTemporaryFile(dir=target.parent, delete=False) as output:
        temporary = Path(output.name)
        try:
            output.write(contents)
            output.flush()
            os.fsync(output.fileno())
            temporary.chmod(0o644)
            temporary.replace(target)
        finally:
            temporary.unlink(missing_ok=True)
    print(f"26C60 桌面配套文件已匹配 {target.name}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("kernel", type=Path)
    parser.add_argument("--source", type=Path)
    args = parser.parse_args()
    if os.environ.get("X1E_MACOS_BUILD", "26C60") == "26C60":
        try:
            desktop_payload(args.kernel, args.source)
        except (ValueError, OSError, KeyError) as error:
            parser.error(str(error))
