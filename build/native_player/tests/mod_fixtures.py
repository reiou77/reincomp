"""Small synthetic inputs for importer tests. No projects, run-time media or game files."""
import struct
import zlib


def manifest(name="test", **features):
    return dict(api=1, id=name, name=name, author="Test", version="1", **features)


def pixel(value=0):
    """A single RGB pixel. Vary its first channel for platform selection tests."""
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))

    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", 1, 1, 8, 2, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(bytes([0, value, 0, 0]))) + chunk(b"IEND", b""))


def grant():
    flag = dict(type="toggle", label="Flag", default=True)
    return manifest("grant", options=dict(convert=flag, skip=flag, amount=dict(
        type="slider", label="Count", default=100, step=50, min=50, max=500)),
        effects=dict(freeSkips=dict(option="skip")),
        rules=[dict(when="convert", event="grant", item=1002, to="gems", amount=dict(option="amount"))])


def field_spec():
    """Only the keys needed for ownership checks. Rows lack playable game data."""
    stage = dict(runtime="field-v1", file="data.stage", program="test.wasm",
                 maps=dict(android="a.map", ios="i.map"), chapter=111, quest=222,
                 subtitle="Subtitle", banner="image", settings=["flag", "number"],
                 scenes=[dict(id=i, environment="zz000000", battle=i == 2) for i in range(1, 4)])
    stage["scenes"][1]["actors"] = [dict(side="ally", model="ch000001", portrait="a"),
                                    dict(side="enemy", model="ch000002", portrait="b")]
    rows = []

    def add(table, **keys):
        rows.append(dict(table="m_" + table, insert=keys))

    add("event_quest_chapter", EventQuestChapterId=111, EventQuestSequenceGroupId=333)
    add("event_quest_sequence_group", EventQuestSequenceGroupId=333, EventQuestSequenceId=444)
    add("event_quest_sequence", EventQuestSequenceId=444, QuestId=222)
    add("quest", QuestId=222)
    for scene in stage["scenes"]:
        add("quest_scene", QuestId=222, QuestSceneId=scene["id"], QuestSceneType=3 if scene["battle"] else 4)
        if scene["battle"]:
            add("quest_scene_battle", QuestSceneId=scene["id"], BattleGroupId=555)
        else:
            rows.append(dict(table="m_quest_scene", match=dict(QuestSceneId=scene["id"]),
                             platforms=["android", "ios"], set=dict(EventMapNumberLower=999999)))
    return dict(manifest("field", stage=stage, patches=rows, options=dict(
        flag=dict(type="toggle", label="Flag", default=False),
        number=dict(type="slider", label="Value", default=60))), version="2")
