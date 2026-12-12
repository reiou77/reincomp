"""Prepare desktop UnityFS assets from the game's original, already-open UnityFS streams."""
from collections import OrderedDict
from concurrent.futures import ThreadPoolExecutor
from functools import lru_cache, wraps
import gc
import hashlib
from importlib import import_module
from importlib.resources import files
from itertools import repeat
import json
from pathlib import Path
import os
import struct
import sys
from threading import get_ident
import time
import zlib

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent))
if extra_packages := os.environ.get('REINCOMP_ASSET_PYTHON'):
    sys.path.append(extra_packages)
import UnityPy
import astc_encoder
from UnityPy.export.Texture2DConverter import get_astc_context, parse_image_data
from UnityPy.files import SerializedFile
from UnityPy.enums.BundleFile import CompressionFlags
from UnityPy.helpers import CompressionHelper
from UnityPy.helpers.TypeTreeNode import TypeTreeNode
from UnityPy.streams import EndianBinaryReader, EndianBinaryWriter
from desktop_shader import convert as convert_shader

CACHE_DIRECTORY = 'desktop-bundles-v2'
WINDOWS64, LINUX64 = 19, 24
CONVERSION_THREADS = max(1, min(4, (getattr(os, 'process_cpu_count', os.cpu_count)() or 1) - 1))
unity_compress_blocks = getattr(CompressionHelper.chunk_based_compress, '__wrapped__',
                                CompressionHelper.chunk_based_compress)
MOON_CLUE_DIGEST = '385ce9591e9b8414b86679689bd05c2474a532964f1a373486067fa5dcb953b1'
MOON_CLUE_FILE = 'CAB-52ca3076e1cf5033943e310a5f869f33'
GUARDIAN_SOLDIER_DIGEST = '3f6acbdb0d2932cee23909f78d5f123526963323fcd7af9f1f78ee601bf760b9'


def converted_cache_key(key):
    if key.startswith(MOON_CLUE_DIGEST + '-'):
        return key + '.waypoint1'
    if key.startswith(GUARDIAN_SOLDIER_DIGEST + '-'):
        return key + '.layout1'
    return key


def repair_moon_clue_waypoint(asset):
    # The bank clue can start between the two camera switch planes. Arm both
    # switches before walking, and take the existing red camera path on arrival.
    graph = asset.objects[-8222967025957899833]
    tree = graph.read_typetree()
    states = {state['_nodeId']: state['_conductors'] for state in tree['_states']}
    approach, waiting = states[2075067574], states[953167755]
    if len(approach) == 2 and len(waiting) == 3:
        return
    if len(approach) != 3 or len(waiting) != 2:
        raise ValueError('Unexpected Moon bank clue conductor list')
    movement = asset.objects[approach[0]['m_PathID']]
    move = movement.read_typetree()
    switch = asset.objects[waiting[0]['m_PathID']].read_typetree()
    if (move['_nodeId'] != 2075067574 or move['_actorObjectId']['id'] != 204
            or move['_nextState']['_stateId'] != 0 or switch['_switchRed']['_stateId'] != 23899918):
        raise ValueError('Unexpected Moon bank clue waypoint')
    waiting.append(approach.pop(0))
    move['_nodeId'] = 953167755
    move['_nextState'] = switch['_switchRed'].copy()
    movement.save_typetree(move)
    graph.save_typetree(tree)


@lru_cache(maxsize=24)
def parallel_astc_context(thread_id, block, threads):
    # An astcenc context cannot service simultaneous decodes. Include the
    # calling thread in the cache key, as UnityPy does for its serial decoder.
    flags = astc_encoder.ASTCConfigFlags
    config = astc_encoder.ASTCConfig(astc_encoder.ASTCProfile.LDR, block, block, 1, quality=0,
                                     flags=flags.USE_DECODE_UNORM8 | flags.DECOMPRESS_ONLY)
    return astc_encoder.ASTCContext(config, threads)


def convert_texture(texture):
    # Unity stores each face's complete mip chain before the next face.
    formats = {34: (4, 8), 45: (4, 8), 46: (4, 8), 47: (4, 16)}
    formats.update({i: (block, 16) for i, block in enumerate((4, 5, 6, 8, 10, 12), 48)})
    formats.update({i: (block, 16) for i, block in enumerate((4, 5, 6, 8, 10, 12), 54)})
    layout = formats.get(texture.m_TextureFormat)
    if not layout:
        return False
    cube = texture.object_reader.type.name == 'Cubemap'
    faces = 6 if cube else 1
    if texture.m_ImageCount != faces or not (texture.m_TextureDimension == 2 or
                                              (cube and texture.m_TextureDimension == 4)):
        raise ValueError(f'Unsupported mobile texture layout for {texture.m_Name}')
    block, size = layout
    original = texture.get_image_data()
    reader = texture.object_reader
    # Android's LDR ASTC blocks decode directly to Unity's RGBA32 channel order.
    # Requesting the logical mip dimensions clips the partial edge blocks.
    astc = reader.platform == 13 and 48 <= texture.m_TextureFormat <= 59
    if astc:
        # Small images cost less to decode serially than to dispatch.
        if CONVERSION_THREADS > 1 and texture.m_Width * texture.m_Height >= 192 * 192:
            context = parallel_astc_context(get_ident(), block, CONVERSION_THREADS)
        else:
            context = get_astc_context((block, block))
        swizzle = astc_encoder.ASTCSwizzle.from_str('RGBA')
    levels = []
    cursor = 0
    for _ in range(faces):
        for i in range(texture.m_MipCount):
            w, h = max(1, texture.m_Width >> i), max(1, texture.m_Height >> i)
            n = ((w + block - 1) // block) * ((h + block - 1) // block) * size
            data = original[cursor:cursor+n]
            if len(data) != n:
                raise ValueError(f'Truncated mip payload for {texture.m_Name}')
            if astc:
                image = astc_encoder.ASTCImage(astc_encoder.ASTCType.U8, w, h, 1)
                context.decompress(data, image, swizzle)
                levels.append(image.data)
            else:
                pixels = parse_image_data(data, w, h, texture.m_TextureFormat, reader.version,
                                          reader.platform, texture.m_PlatformBlob, flip=False)
                if pixels.mode != 'RGBA':
                    pixels = pixels.convert('RGBA')
                levels.append(pixels.tobytes())
            cursor += n
    if cursor != len(original):
        raise ValueError(f'Unexpected mip payload for {texture.m_Name} ({cursor}/{len(original)})')
    texture.m_TextureFormat = 4
    texture.image_data = b''.join(levels)
    texture.m_CompleteImageSize = len(texture.image_data) // faces
    if texture.m_StreamData:
        texture.m_StreamData.path = ''
        texture.m_StreamData.offset = texture.m_StreamData.size = 0
    texture.save()
    return True


def unityfs_blocks(bundle, raw):
    reader = EndianBinaryReader(raw, endian='>')
    reader.read_string_to_null()
    reader.read_u_int()
    reader.read_string_to_null()
    reader.read_string_to_null()
    return bundle.read_fs(reader)


def convert_platform_only_bundle(bundle, target=WINDOWS64):
    # Rebuilding a prefab's object table can change the order in which Unity
    # loads its transforms. Preserve the serialized member when only its build
    # target changes, including for models whose hierarchy is cloned in battle.
    if len(bundle.files) != 1:
        return None
    name, asset = next(iter(bundle.files.items()))
    if (name == MOON_CLUE_FILE or not isinstance(asset, SerializedFile) or asset.header.version != 21
            or asset.header.endian != '<' or asset._m_target_platform not in (13, WINDOWS64, LINUX64)
            or any(obj.type.name in ('Texture2D', 'Cubemap', 'Shader') for obj in asset.objects.values())):
        return None
    source = asset.reader.bytes
    version = asset.unity_version.encode('ascii') + b'\0'
    # SerializedFile v21 has a 20-byte header followed by the engine version and target.
    offset = 20 + len(version)
    if source[20:offset + 4] != version + asset._m_target_platform.to_bytes(4, 'little'):
        return None
    expected = source[:offset] + target.to_bytes(4, 'little') + source[offset + 4:]
    member = EndianBinaryReader(expected)
    member.flags = asset.flags
    bundle.files[name] = member
    out = bundle.save(packer='lz4')
    nodes, blocks = unityfs_blocks(bundle, out)
    if len(nodes) != 1 or nodes[0].path != name or nodes[0].flags != member.flags:
        raise ValueError('Converted bundle member differs')
    blocks.Position = nodes[0].offset
    if blocks.read(nodes[0].size) != expected:
        raise ValueError('Converted serialized contents differ')
    return out


def convert_shader_object(obj, cache):
    # Character materials can embed identical shaders in different bundles.
    # Keep only their serialized bytes so the cache never retains an asset file.
    key = None
    limit = 256 * 1024
    asset = obj.assets_file
    typ = obj.serialized_type
    if (cache is not None and obj.byte_size <= limit and asset._enable_type_tree
            and typ and typ.node and typ.old_type_hash and any(typ.old_type_hash)):
        key = (asset.unity_version, asset.header.version, asset.header.endian,
               typ.old_type_hash, obj.get_raw_data())
        if key in cache:
            cache.move_to_end(key)
            obj.set_raw_data(cache[key])
            return
    shader = obj.read()
    if shader.platforms == [9]:
        convert_shader(shader)
        if key is not None and len(obj.data) <= limit:
            cache[key] = obj.data
            if len(cache) > 16:
                cache.popitem(last=False)
    elif 15 not in shader.platforms:
        raise ValueError(f'No desktop shader for {shader.m_ParsedForm.m_Name}')


def convert_bundle(raw, crc=0, *, target=WINDOWS64, shader_cache=None):
    if target not in (WINDOWS64, LINUX64):
        raise ValueError(f'Unsupported desktop bundle platform {target}')
    if not raw.startswith(b'UnityFS\0'):
        raise ValueError(f'Unexpected file header {raw[:12].hex()}')
    bundle = UnityPy.load(raw).file
    if crc:
        _, blocks = unityfs_blocks(bundle, raw)
        if zlib.crc32(blocks.bytes) != crc:
            raise ValueError('Game-supplied bundle CRC does not match the original stream')
    preserved = convert_platform_only_bundle(bundle, target)
    if preserved is not None:
        return preserved
    files = {}
    for name, asset in bundle.files.items():
        if not isinstance(asset, SerializedFile):
            continue
        files[name] = set(asset.objects)
        if name == MOON_CLUE_FILE:
            repair_moon_clue_waypoint(asset)
        if asset._m_target_platform in (WINDOWS64, LINUX64):
            # Both players use the same converted desktop GL shader and texture data.
            asset._m_target_platform = target
            continue
        if asset._m_target_platform != 13:
            raise ValueError(f'{name} targets platform {asset._m_target_platform}')
        for obj in asset.objects.values():
            if obj.type.name in ('Texture2D', 'Cubemap'):
                convert_texture(obj.read())
            elif obj.type.name == 'Shader':
                convert_shader_object(obj, shader_cache)
        asset._m_target_platform = target
    if not files:
        raise ValueError('UnityFS contains no serialized asset')
    out = bundle.save(packer='lz4')
    reopened = UnityPy.load(out).file
    if set(reopened.files) != set(bundle.files):
        raise ValueError('Converted bundle member list differs')
    for name, ids in files.items():
        asset = reopened.files[name]
        if asset._m_target_platform != target or set(asset.objects) != ids:
            raise ValueError(f'Converted object inventory differs in {name}')
    return out


def request_batches(folder, stop):
    """Arm the directory notification before looking for pending conversions."""
    if os.name == 'nt':
        import ctypes
        from ctypes import wintypes
        kernel = ctypes.WinDLL('kernel32', use_last_error=True)
        watch = kernel.FindFirstChangeNotificationW
        watch.argtypes = [wintypes.LPCWSTR, wintypes.BOOL, wintypes.DWORD]
        watch.restype = wintypes.HANDLE
        advance = kernel.FindNextChangeNotification
        advance.argtypes = [wintypes.HANDLE]
        wait = kernel.WaitForSingleObject
        wait.argtypes = [wintypes.HANDLE, wintypes.DWORD]
        wait.restype = wintypes.DWORD
        close = kernel.FindCloseChangeNotification
        close.argtypes = [wintypes.HANDLE]
        handle = watch(str(folder), False, 1)  # FILE_NOTIFY_CHANGE_FILE_NAME
        if handle and handle != wintypes.HANDLE(-1).value:
            try:
                while not stop.is_set():
                    yield folder.glob('*.request')
                    result = wait(handle, 250)
                    while result == 258 and not stop.is_set():
                        result = wait(handle, 250)
                    if stop.is_set():
                        return
                    if result != 0 or not advance(handle):
                        break
            finally:
                close(handle)
    while not stop.is_set():
        yield folder.glob('*.request')
        stop.wait(0.05)


def collect_bundle_cycles(converted_bytes):
    # UnityPy's file, reader and environment objects reference each other.
    # Count bytes rather than objects so a handful of large texture bundles
    # cannot retain hundreds of MiB while the converter waits for more work.
    if converted_bytes < 4 * 1024 * 1024:
        return converted_bytes
    gc.collect()
    return 0


def serve(folder, stop):
    folder.mkdir(exist_ok=True)
    # The cache can hold thousands of converted files. Watch only the small
    # queue, including requests that arrived before the converter started.
    inbox = folder / 'pending'
    inbox.mkdir(exist_ok=True)
    shaders = OrderedDict()
    converted_bytes = 0
    for pending in request_batches(inbox, stop):
        for request in pending:
            destination = folder / (converted_cache_key(request.stem) + '.winbundle')
            failure = destination.with_suffix('.error')
            try:
                if failure.exists():
                    # Earlier players cached brief Windows sharing violations as permanent failures.
                    if not retry_shared_file(failure.read_bytes).startswith(b'PermissionError:'):
                        retry_shared_file(request.unlink)
                        continue
                    retry_shared_file(failure.unlink)
                if destination.exists():
                    retry_shared_file(request.unlink)
                    continue
                digest, crc = request.stem.split('-')
                raw = retry_shared_file(request.read_bytes)
                converted_bytes += len(raw)
                if hashlib.sha256(raw).hexdigest() != digest:
                    raise ValueError('Input stream digest differs')
                out = convert_bundle(raw, int(crc, 16), shader_cache=shaders)
                converted_bytes += len(out)
                temporary = destination.with_suffix('.writing')
                retry_shared_file(temporary.write_bytes, out)
                retry_shared_file(temporary.replace, destination)
                retry_shared_file(request.unlink)
            except Exception as error:
                if request.exists():
                    retry_shared_file(failure.write_text, f'{type(error).__name__}: {error}')
                    # Keeping a failed request in the watch queue makes every
                    # later load revisit it. The error remains in the cache.
                    retry_shared_file(request.unlink)
            finally:
                raw = out = None
                converted_bytes = collect_bundle_cycles(converted_bytes)


def retry_shared_file(operation, *args):
    # Antivirus and other file observers can hold newly published files briefly.
    deadline = time.monotonic() + 10
    while True:
        try:
            return operation(*args)
        except PermissionError:
            if time.monotonic() >= deadline:
                raise
            time.sleep(0.05)


@lru_cache(maxsize=1)
def compression_pool():
    return ThreadPoolExecutor(max_workers=CONVERSION_THREADS)


@wraps(unity_compress_blocks)
def compress_bundle_blocks(data, flags):
    if (flags & 0x3f) != CompressionFlags.LZ4 or len(data) < 2 * 1024 * 1024 or CONVERSION_THREADS == 1:
        return unity_compress_blocks(data, flags)

    # Each UnityFS block is independent. Start each work item at a block
    # boundary so UnityPy emits the same compressed bytes and block table.
    block_size = CompressionHelper.COMPRESSION_CHUNK_SIZE_MAP[CompressionFlags.LZ4]
    group_size = ((len(data) - 1) // (CONVERSION_THREADS * block_size) + 1) * block_size
    view = memoryview(data)
    groups = (view[i:i + group_size] for i in range(0, len(data), group_size))
    parts = list(compression_pool().map(unity_compress_blocks, groups, repeat(flags)))
    return b''.join(payload for payload, _ in parts), [block for _, blocks in parts for block in blocks]


def use_fast_lz4():
    import lz4.block

    # UnityPy defaults to high-compression search even for ordinary LZ4.
    # The private runtime cache is decoded by Unity's same LZ4 reader.
    CompressionHelper.COMPRESSION_MAP[CompressionFlags.LZ4] = (
        lambda data: lz4.block.compress(data, mode='fast', store_size=False))
    CompressionHelper.chunk_based_compress = compress_bundle_blocks


class WorkerTypeTreeNode(TypeTreeNode):
    _encoded_v21 = None
    shader_write_plan = None

    @staticmethod
    @lru_cache(maxsize=32)
    def parse_v21(data):
        count, string_size = struct.unpack_from('<ii', data)
        nodes = struct.Struct('<hBBIIiiiQ')
        string_start = 8 + count * nodes.size
        strings = EndianBinaryReader(data[string_start:], endian='<')
        common = import_module('UnityPy.helpers.TypeTreeNode').get_common_strings()
        names = {}
        # UnityPy writes common names by offset (except offset zero), then
        # appends local names in their first occurrence order.
        offsets = {name: (offset | 0x80000000 if offset else None) for offset, name in common.items()}
        next_offset = 0
        canonical = True

        def read_name(ref):
            nonlocal canonical, next_offset
            if ref in names:
                return names[ref]
            if ref & 0x80000000:
                offset = ref & 0x7fffffff
                value = common.get(offset, str(offset))
            else:
                strings.Position = ref
                value = strings.read_string_to_null()
            names[ref] = value
            if canonical:
                expected = offsets.get(value)
                if expected is None:
                    offsets[value] = expected = next_offset
                    encoded = value.encode('utf8', 'surrogateescape') + b'\0'
                    next_offset += len(encoded)
                    canonical = data.startswith(encoded, string_start + expected)
                canonical = canonical and ref == expected
            return value

        path = []
        for version, depth, flags, kind, field, size, index, meta, ref_hash in nodes.iter_unpack(
                memoryview(data)[8:string_start]):
            if depth > len(path) or (depth == 0 and path):
                root = TypeTreeNode.parse_blob(EndianBinaryReader(data, endian='<'), 21)
                return WorkerTypeTreeNode(**root.to_dict())
            node_type = TypeTreeNode if depth else WorkerTypeTreeNode
            node = node_type(depth, read_name(kind), read_name(field), size, version, [],
                             m_TypeFlags=flags, m_Index=index, m_MetaFlag=meta, m_RefTypeHash=ref_hash)
            if depth:
                path[depth - 1].m_Children.append(node)
            path[depth:] = [node]
        root = path[0]
        if canonical and next_offset == string_size:
            root._encoded_v21 = data
        return root

    def dump_blob(self, writer, version):
        if version != 21 or writer.endian != '<':
            return super().dump_blob(writer, version)
        # Bundle saves repeatedly serialize these same read-only schema roots.
        # Cache UnityPy's canonical encoding, including its string table order.
        if self._encoded_v21 is None:
            encoded = EndianBinaryWriter(endian='<')
            super().dump_blob(encoded, version)
            data = encoded.bytes
            if len(data) <= 128 * 1024:
                self._encoded_v21 = data
            writer.write(data)
        else:
            writer.write(self._encoded_v21)

    @classmethod
    def parse_blob(cls, reader, version):
        if version == 21 and reader.endian == '<':
            start = reader.Position
            count = reader.read_int()
            strings = reader.read_int()
            reader.Position = start
            # Each v21 node occupies 32 bytes, followed by the shared string table.
            size = 8 + 32 * count + strings
            if 0 < count <= 2500 and strings >= 0 and size <= 128 * 1024:
                data = reader.read(size)
                if len(data) == size:
                    return cls.parse_v21(data)
                reader.Position = start
        return TypeTreeNode.parse_blob(reader, version)


def worker_common_strings(table):
    # A bundle with its own type trees only needs the common field names.
    # UnityPy otherwise decodes the entire class database on its first read.
    from UnityPy.helpers.Tpk import get_common_strings
    try:
        cached = json.loads(table.read_bytes())
        source = files('UnityPy.resources').joinpath('lzma.tpk').read_bytes()
        if cached['source'] != hashlib.sha256(source).hexdigest():
            return get_common_strings
        names = {int(k): v for k, v in cached['strings'].items()}
        if not names or not all(isinstance(name, str) for name in names.values()):
            return get_common_strings
    except (OSError, ValueError, AttributeError, TypeError, KeyError):
        return get_common_strings

    def lookup(version=None):
        return names if version is None else get_common_strings(version)

    return lookup


def configure_worker():
    use_fast_lz4()
    # Only the standalone converter shares parsed trees. It treats source
    # schemas as read-only, including when saving a shader with a custom writer.
    import_module('UnityPy.files.SerializedFile').TypeTreeNode = WorkerTypeTreeNode
    tree_module = import_module('UnityPy.helpers.TypeTreeNode')
    tree_module.get_common_strings = worker_common_strings(Path(__file__).with_name('unity-common-strings.json'))
    # The dedicated worker keeps its imported classes for its entire life.
    # Avoid scanning them again whenever we release a batch of UnityPy files.
    gc.collect()
    gc.freeze()


if __name__ == '__main__':
    import threading
    configure_worker()
    stop = threading.Event()
    def stop_on_parent_exit():
        sys.stdin.buffer.read()
        stop.set()
    threading.Thread(target=stop_on_parent_exit, daemon=True).start()
    serve(Path(sys.argv[1]) / CACHE_DIRECTORY, stop)
