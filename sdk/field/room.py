"""An idle event map for the two handheld fields. No timeline runs on this map."""
from hashlib import md5
from zlib import crc32

MAP = "eventmap)marathon)9999999999999n"


def header(data, marker):
    """Read and write the same Octo header format as Bunker's unityasset library."""
    if marker not in (0x31, 0x32) or not data:
        raise ValueError("Unsupported map source")
    name = MAP.encode("ascii")
    key = bytearray(2 * len(name))
    key[::2] = name
    key[1::2] = bytes(255 - b for b in reversed(name))
    salt = 0xbb
    for b in key:
        salt = ((salt >> 1) | (salt & 1) << 7) ^ b
    result = bytearray(data)
    for i in range(1, min(256, len(data)) if marker == 0x31 else len(data)):
        result[i] ^= key[i % len(key)] ^ salt
    result[0] = ord("U") if data[0] == marker else marker
    return bytes(result)


def make_room(player, platform):
    import UnityPy
    source = player/'data/assets/assets/revisions/0/assetbundle/eventmap/marathon/9999999999999n.assetbundle'
    raw = source.read_bytes()
    if md5(raw).hexdigest() != 'c5a4d64865edce74f39cb49d0617bab7':
        raise ValueError('Expected the unused Global 3.7.1 event map template')
    bundle = UnityPy.load(header(raw, raw[0])).file
    if len(bundle.files) != 1:
        raise ValueError('Expected a single event map')
    asset, = bundle.files.values()
    asset._m_target_platform = {"android": 13, "ios": 9}[platform]
    found = set()
    for obj in asset.objects.values():
        if obj.type.name != "MonoBehaviour":
            continue
        name = obj.read().m_Script.read().m_ClassName
        if name not in ("EventMapProperty", "FiniteStateMachine", "NovelPlayTimeline"):
            continue
        found.add(name)
        tree = obj.read_typetree()
        if name == "EventMapProperty":
            tree.update(_scenarioTextArray=[], _scenarioTextPathArray=[],
                        _withoutPicturebookMenu=1, _withoutHeaderAndNavigationMenu=1)
        elif name == "FiniteStateMachine":
            state, = tree["_states"]
            state.update(_name="Interactive field", _conductors=[])
        else:
            tree["_conductorEnabled"] = 0
        obj.save_typetree(tree)
    if len(found) != 3 or asset.externals:
        raise ValueError("Incompatible event map schema")
    # The game checks the CRC of the serialized contents before opening the map.
    crc = crc32(asset.save())
    return header(bundle.save(), 0x31), crc
