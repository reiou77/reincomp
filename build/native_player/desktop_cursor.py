"""Desktop controller.conf extension. The editor decodes images locally.

Keep the small fields and bindings first for older players that only read 4 KiB.
The last line contains a 96 x 96 RGBA square, including transparent padding.
"""
import re


def validate(value):
    if value == "system":
        return value
    if not isinstance(value, str) or len(value) > 74000:
        raise ValueError("Invalid mouse cursor")
    match = re.fullmatch(r"custom,([0-9]{2}),([0-9]{1,2}),([0-9]{1,2}),([0-9a-f]{73728})", value)
    if not match:
        raise ValueError("Choose a valid cursor image")
    size, x, y, image = match.groups()
    if not 16 <= int(size) <= 96 or max(int(x), int(y)) >= 96:
        raise ValueError("Invalid cursor size or click point")
    if not any(bytes.fromhex(image)[3::4]):
        raise ValueError("The cursor image is completely transparent")
    return value


def read(path):
    try:
        with path.open(encoding="ascii") as stream:
            for line in stream:
                if line.startswith("pointer="):
                    return validate(line.rstrip("\r\n")[8:])
    except (OSError, ValueError):
        pass
    return "system"


def serialize(path, submitted):
    value = read(path) if submitted is None else validate(submitted)
    return "" if value == "system" else f"pointer={value}\n"
