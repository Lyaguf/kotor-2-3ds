"""Resolve PC resources from the game and optional Workshop installation."""
from pathlib import Path
from struct import iter_unpack, unpack_from

from module import erf, fields, rim, string


FORMATS = {
    'tga': 3, 'wav': 4, 'mdl': 2002, 'nss': 2009, 'ncs': 2010, 'are': 2012,
    'ifo': 2014, 'wok': 2016, '2da': 2017, 'txi': 2022, 'git': 2023, 'uti': 2025,
    'utc': 2027, 'dlg': 2029, 'utt': 2032, 'uts': 2035, 'ute': 2040, 'utd': 2042,
    'utp': 2044, 'gui': 2047, 'utm': 2051, 'dwk': 2052, 'pwk': 2053, 'jrl': 2056, 'utw': 2058,
    'lyt': 3000, 'vis': 3001, 'pth': 3003, 'lip': 3004, 'tpc': 3007, 'mdx': 3008,
}
ARCHIVES = (('.rim', rim), ('_s.rim', rim), ('_dlg.erf', erf), ('.mod', erf))


def _entries(folder):
    return {p.name.lower(): p for p in folder.iterdir()}


class Resources:
    def __init__(self, game, mod):
        self.game = game
        self.mod = mod
        self.roots = [game] if not mod else [game, mod]
        self.overrides = {}
        self._layers = []
        modules = set()
        base = _entries(game)
        for root in self.roots:
            folders = base if root == game else _entries(root)
            files = _entries(folders['modules']) if 'modules' in folders else {}
            self._layers.append(files)
            # Companion archives can patch another layer, but don't define a module.
            for name in files:
                if name.endswith(('.rim', '.mod')) and not name.endswith('_s.rim'):
                    modules.add(name[:-4])
            if 'override' in folders:
                for path in folders['override'].rglob('*.*'):
                    kind = FORMATS.get(path.suffix[1:].lower())
                    if kind is not None and path.is_file():
                        self.overrides[path.stem.lower(), kind] = path
        self.modules = sorted(modules)
        self.tlk = (self.roots[-1] / 'dialog.tlk').read_bytes()

        key = base['chitin.key'].read_bytes()
        nb, nk, ob, ok = unpack_from('<4I', key, 8)
        self.archives = []
        self._tables = {}
        # KEY paths use Windows casing even on case-sensitive installations.
        data = _entries(base['data'])
        for i in range(nb):
            offset, length = unpack_from('<IH', key, ob + i * 12 + 4)
            path = Path(key[offset:offset+length].rstrip(b'\0').decode().replace('\\', '/'))
            self.archives.append(data[path.name.lower()] if path.parent.name.lower() == 'data' else game / path)
        self.keys = {(string(n), t): k for n, t, k in iter_unpack('<16sHI', memoryview(key)[ok:ok+22*nk])}
        self.textures = _entries(base['texturepacks'])['swpc_tex_tpa.erf']
        with self.textures.open('rb') as f:
            count, _, keys, entries = unpack_from('<4I', f.read(32), 16)
            f.seek(entries)
            table = f.read(count * 8)
            f.seek(keys)
            self.offsets = {string(n): unpack_from('<II', table, 8*i)
                            for n, i, _ in iter_unpack('<16sII', f.read(count * 24))}

        self.module = {}
        self._selected = None
        self.select('001ebo')

    def select(self, module_id):
        """Keep only the selected module resident, layering patches over original resources."""
        module_id = module_id.lower()
        if module_id == self._selected:
            return
        if module_id not in self.modules:
            raise KeyError(module_id)
        self._selected = None
        self.module.clear()
        source = 'base' if module_id + '.rim' in self._layers[0] else 'added'
        for layer, files in enumerate(self._layers):
            for suffix, load in ARCHIVES:
                path = files.get(module_id + suffix)
                if path is not None:
                    self.module.update(load(path))
                    if source == 'base' and (layer or suffix == '.mod'):
                        source = 'patched'
        # Two restored scene links point at resources shipped one level or
        # one character away. Never displace an installed correction.
        if module_id == '299tel' and '298tel' in self.modules:
            counter = ('hk51_1_ct', 2044)
            if counter not in self.module and counter not in self.overrides and counter not in self.keys:
                for layer in reversed(self._layers):
                    archive = layer.get('298tel.mod')
                    if archive and (template := next((data for key, data in erf(archive) if key == counter), None)):
                        self.module[counter] = template
                        break
        if module_id == '902mal' and ('a_playmovie', 2010) in self.module:
            if ('a_plamovie', 2010) not in self.keys and ('a_plamovie', 2010) not in self.overrides:
                self.module.setdefault(('a_plamovie', 2010), self.module['a_playmovie', 2010])
        # Several modules reuse another area's ARE, GIT and layout resref.
        self.area = fields(self.get('module', 2014))['mod_entry_area'].lower()
        self.source = source
        self._selected = module_id

    def select_global(self):
        """Read shared templates without shadowing them with the current module."""
        self.module.clear()
        self._selected = None

    def effective(self, kinds):
        """Yield each effective resource once, preserving module-local name collisions."""
        self.select_global()
        try:
            for ref, kind in sorted(set(self.keys) | self.overrides.keys()):
                if kind in kinds:
                    yield '', ref, kind, self.get(ref, kind)
            for module in self.modules:
                self.select(module)
                for ref, kind in sorted(self.module):
                    if kind in kinds and (ref, kind) not in self.overrides:
                        yield module, ref, kind, self.get(ref, kind)
        finally:
            self.select('001ebo')

    def get(self, ref, kind):
        resource = ref.lower(), kind
        if resource in self.overrides:
            return self.overrides[resource].read_bytes()
        if resource in self.module:
            return self.module[resource]
        key = self.keys[resource]
        archive = key >> 20
        with self.archives[archive].open('rb') as f:
            if archive not in self._tables:
                count, _, table = unpack_from('<3I', f.read(20), 8)
                f.seek(table)
                self._tables[archive] = f.read(16 * count)
            offset, size = unpack_from('<II', self._tables[archive], 16 * (key & 0xfffff) + 4)
            f.seek(offset)
            return f.read(size)

    def diffuse(self, ref):
        ref = ref.lower()
        if (ref, 3007) in self.overrides or (ref, 3007) in self.module:
            return self.get(ref, 3007)
        with self.textures.open('rb') as f:
            offset, size = self.offsets[ref]
            f.seek(offset)
            return f.read(size)
