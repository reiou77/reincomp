"""Make a private, separately named depth-writing material from this player's UI shader."""
from hashlib import sha256
from pathlib import Path
import sys
from zipfile import ZipFile


TARGETS = {"windows": (19, 15), "linux": (24, 15), "android": (13, 9), "ios": (9, 14)}


def make_shader(player: Path, platform="windows", ipa=None):
    sys.path.insert(0, str(player/'pods/packages'))
    import UnityPy
    target, graphics = TARGETS[platform]
    if platform == "ios":
        with ZipFile(ipa) as archive:
            choices = [f for f in archive.namelist() if f.endswith('/Data/Resources/unity_builtin_extra')]
            if len(choices) != 1:
                raise ValueError("Select the matching iOS game IPA with Unity resources.")
            base = UnityPy.load(archive.read(choices[0]))
    elif platform == "android":
        base = UnityPy.load(str(player/'data/apk-assets/bin/Data/Resources/unity_builtin_extra'))
    else:
        # Both desktop players use GL Core. Linux changes the serialized BuildTarget.
        base = UnityPy.load(str(player/'game/WindowsPlayer_Data/Resources/unity_builtin_extra'))
    shader = next(o for o in base.objects if o.type.name == 'Shader' and o.path_id == 10770)
    content = shader.read_typetree()
    form = content['m_ParsedForm']
    if form['m_Name'] != 'UI/Default' or content['platforms'] != [graphics]:
        raise ValueError(f'Unexpected Unity 2019 shader for {platform}')
    form['m_Name'] = 'Field/Opaque'
    for sub in form['m_SubShaders']:
        sub['m_Tags']['tags'] = [('QUEUE', 'Geometry'), ('RenderType', 'Opaque')]
        for item in sub['m_Passes']:
            st = item['m_State']
            st['zWrite'] = dict(name='<noninit>', val=1.)
            st['zTest'] = dict(name='<noninit>', val=4.)
            for key in ('srcBlend', 'srcBlendAlpha', 'destBlend', 'destBlendAlpha'):
                st['rtBlend0'][key]['val'] = float(key.startswith('src'))

    # Keep a compatible serialization schema. Remove every original asset,
    # external reference and label. Never patch a file in the player's cache.
    cache = player/'data/desktop-bundles-v2'
    template = '07fc8300e3228ca91cdb5a1ba647fc54982fd2d3e7cdae7614af6f0a75f18e2c'
    preferred = list(cache.glob(f'{template}-*.winbundle'))
    for path in preferred + sorted(cache.glob('*.winbundle')):
        if not 8192 < path.stat().st_size < 300000:
            continue
        env = UnityPy.load(str(path))
        if not env.file or len(env.file.files) != 1:
            continue
        objs = {o.type.name: o for o in env.objects}
        if 'Shader' not in objs or 'AssetBundle' not in objs or objs['Shader'].assets_file.externals:
            continue
        bundle = env.file
        obj, asset = objs['AssetBundle'], objs['Shader']
        name = 'field_materials_v1'
        root = obj.read_typetree()
        ref = {'m_FileID': 0, 'm_PathID': asset.path_id}
        root.update(m_Name=name, m_AssetBundleName=name, m_Dependencies=[],
                    m_PreloadTable=[ref], m_Container=[('assets/field/opaque.shader',
                        {'preloadIndex': 0, 'preloadSize': 1, 'asset': ref})])
        obj.save_typetree(root)
        asset.save_typetree(content)
        file = asset.assets_file
        file._m_target_platform = target
        file.objects = {o.path_id: o for o in (asset, obj)}
        unique = 'CAB-' + sha256((name+form['m_Name']).encode()).hexdigest()[:32]
        bundle.files = {unique: file}
        raw = bundle.save()
        check = UnityPy.load(raw)
        assert sorted(o.type.name for o in check.objects) == ['AssetBundle', 'Shader']
        saved = next(o for o in check.objects if o.type.name == "Shader")
        if int(saved.assets_file.target_platform) != target or saved.read_typetree()["platforms"] != [graphics]:
            raise ValueError(f"Incorrect material target for {platform}")
        return raw
    raise ValueError('Launch the player once and enter the field to populate its desktop bundle cache.')
