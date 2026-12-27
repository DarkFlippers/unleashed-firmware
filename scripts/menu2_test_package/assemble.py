#!/usr/bin/env python3
import argparse, csv, gzip, hashlib, io, json, struct, tarfile, tempfile, zlib
from pathlib import Path, PurePosixPath
from elftools.elf.elffile import ELFFile
import heatshrink2
from flipper.assets.heatshrink_stream import HeatshrinkDataStreamHeader as Header
from flipper.assets.tarball import compress_tree_tarball, tar_sanitizer_filter

STOCK_SHA='dda03e8027bc4685d8d97729e582e79b918ea23dc66efa673e045ea9ba55c716'
APP='apps/Tools/menu_switch_1688.fap'
SETTINGS='apps/assets/main_menu_settings.fap'
BASE=0x08000000
LIMIT=0x080D7000
NAMES=('update.fuf','updater.bin','firmware.dfu','resources.ths')
FOLDER=('menu-switch-stock','menu-switch-menu2')
API=(88,42)
VERSION=('1688','1688-m2s')


def sha(data): return hashlib.sha256(data).hexdigest()

def safe(blob):
    with tarfile.open(fileobj=io.BytesIO(blob),mode='r:*') as archive:
        files,dirs={},set()
        for member in archive:
            name=PurePosixPath(member.name)
            assert not name.is_absolute() and '..' not in name.parts
            if member.isdir(): dirs.add(str(name)); continue
            assert member.isfile() and str(name) not in files
            with archive.extractfile(member) as f: files[str(name)]=f.read()
        return files,dirs

def outer(path, name):
    entries, _=safe(path.read_bytes()); assert all(n.startswith(name+'/') and len(n.split('/'))==2 for n in entries)
    files={n.split('/')[1]:v for n,v in entries.items()}
    assert set(files)==set(NAMES)|{'splash.bin','radio.bin'}
    return files

def res_unpack(blob):
    h=Header.unpack(blob[:7]); assert blob[4]==Header.VERSION and (h.window_size,h.lookahead_size)==(13,6)
    return safe(heatshrink2.decompress(blob[7:],window_sz2=h.window_size,lookahead_sz2=h.lookahead_size))

def dfu(blob):
    assert blob[:6]==b'DfuSe\x01' and blob[10:18]==b'\x01Target\0'
    assert struct.unpack_from('<I',blob,6)[0]==len(blob)-16
    address,size=struct.unpack_from('<II',blob,285)
    assert address==BASE and address+size<LIMIT and size==len(blob)-309
    assert struct.unpack_from('<II',blob,277)==(size+8,1)
    assert struct.unpack_from('<HHHH3sB',blob,len(blob)-16)==(0xffff,0xdf11,0x0483,0x011a,b'UFD',16)
    assert (zlib.crc32(blob[:-4])^0xffffffff)==int.from_bytes(blob[-4:],'little')
    image=blob[293:-16]; sp,reset=struct.unpack_from('<II',image)
    assert 0x20000000<sp<=0x20040000 and sp%8==0 and reset&1 and BASE<reset<BASE+size
    return image

def kv(blob): return dict(line.split(': ',1) for line in blob.decode().splitlines() if ': ' in line and not line.startswith('#'))

def tree(dst, files, dirs):
    for key in dirs: (dst/key).mkdir(parents=True,exist_ok=True)
    for key, data in files.items():
        p=dst/key; p.parent.mkdir(parents=True,exist_ok=True); p.write_bytes(data)

def tracked(files):
    paths=set()
    for line in files['Manifest'].decode().splitlines():
        if line.startswith('F:'):
            _,digest,size,name=line.split(':',3); data=files[name]
            assert name not in paths and len(data)==int(size) and hashlib.md5(data).hexdigest()==digest
            paths.add(name)
    return paths

def stock_input():
    path=ROOT/'flipper-z-f7-update-1688-stock.tgz'; assert sha(path.read_bytes())==STOCK_SHA
    pack=outer(path,'f7-update-1688'); meta=kv(pack['update.fuf'])
    assert meta['Target']=='7' and meta['Info']==VERSION[0] and meta['Resources']=='resources.ths'
    for name,key in [('radio.bin','Radio CRC'),('updater.bin','Loader CRC')]:
        assert struct.pack('<I',zlib.crc32(pack[name]))==bytes.fromhex(meta[key])
    assert int.from_bytes(bytes.fromhex(meta['Radio address']),'little')==LIMIT
    return pack,meta

def imports_and_meta(raw, exported, name=None):
    elf=ELFFile(io.BytesIO(raw)); assert elf['e_machine']=='EM_ARM'
    meta=elf.get_section_by_name('.fapmeta').data()
    assert struct.unpack_from('<IIHHH',meta)==(0x52474448,1,API[1],API[0],7)
    if name: assert meta[20:52].split(b'\0')[0]==name.encode()
    syms={s.name for s in elf.get_section_by_name('.symtab').iter_symbols() if s['st_shndx']=='SHN_UNDEF' and s.name}
    assert syms<=exported,sorted(syms-exported)
    return syms

def exports(fw):
    api=list(csv.reader((fw/'targets/f7/api_symbols.csv').open())); assert api[1][2]=='.'.join(map(str,API))
    return {r[2] for r in api if r[0] in ('Function','Variable') and r[1]=='+'}

def compare_elf(build,image):
    elf=ELFFile(io.BytesIO((build/'firmware.elf').read_bytes())); syms=elf.get_section_by_name('.symtab')
    def symbol(n): return syms.get_symbol_by_name(n)[0]
    assert image==(build/'firmware.bin').read_bytes()
    for seg in elf.iter_segments():
        if seg['p_type']=='PT_LOAD' and seg['p_filesz']:
            first=seg['p_paddr']-BASE; last=first+seg['p_filesz']; assert 0<=first<last<=len(image) and seg.data()==image[first:last]
    assert symbol('__free_flash_start__')['st_value']==BASE+len(image)
    assert not any('loader_recent_' in s.name or 'file_breadcrumb_' in s.name or 'archive_breadcrumb_' in s.name or 'firmware_api_resolve_packed' in s.name for s in syms.iter_symbols())
    assert all(elf.get_section_by_name(x) is None for x in ('.api_hashes','.api_packed','.api_source'))
    assert symbol('_ZL13elf_api_table')['st_size']%8==0
    iface=symbol('firmware_api_interface')['st_value']-BASE
    ptr=struct.unpack_from('<I',image,iface)[0]-BASE
    assert struct.unpack_from('<HH',image,ptr)==API
    assert b'/int/.main_menu.categories\0' in image and b'/int/.main_menu.settings\0' in image
    assert all(s.encode()+b'\0' in image for s in ('m2-local','1688-m2s','9d2de5d5'))
    for feature in ('Bluetooth','Games','Media','Scripts','Tools'): assert symbol('A_Menu2'+feature+'_14')['st_size']>0
    return symbol('_ZL13elf_api_table')['st_size']

def offline_manifest(meta,version):
    fields=['Filetype','Version','Info','Target','Loader','Loader CRC','Firmware']
    p=meta|{'Info':version}
    return (''.join(f'{k}: {p[k]}\n' for k in fields)+'Radio: \nRadio address: 00 00 00 00\nRadio version: 00 00 00 00 00 00\nRadio CRC: 00 00 00 00\nResources: resources.ths\n').encode()

def stage(fw):
    b=fw/'build/f7-firmware-C'; app=b/'.extapps/main_menu_settings.fap'
    stock,meta=stock_input(); sf=stock['firmware.dfu']; mf=(b/'firmware.dfu').read_bytes()
    images=[dfu(f) for f in (sf,mf)]; assert len(images[1])<=len(images[0])
    assert all(s.encode()+b'\0' in images[0] for s in ('dev-cfw','1688','9d2de5d5'))
    api_table=compare_elf(b,images[1]); imports=imports_and_meta(app.read_bytes(),exports(fw))
    sf_res=stock['resources.ths']; files,dirs=res_unpack(sf_res)
    assert tracked(files)==set(files)-{'Manifest'} and APP not in files and not any(p.startswith('update/') for p in files)
    new_settings=app.read_bytes(); assert b'.main_menu.categories\0' in new_settings and b'.main_menu.categories\0' not in files[SETTINGS]
    assert b'Right Short: Recent\0' not in files['apps/assets/desktop_settings.fap']
    files[SETTINGS]=new_settings
    slim=ROOT/'menu-resources.ths'
    with tempfile.TemporaryDirectory() as t:
        dst=Path(t); old_manifest=files.pop('Manifest'); tree(dst,files,dirs)
        lines=old_manifest.splitlines(keepends=True)
        indices=[i for i,line in enumerate(lines) if line.startswith(b'F:') and line.rstrip(b'\r\n').endswith(b':'+SETTINGS.encode())]
        assert len(indices)==1
        lines[indices[0]]=f'F:{hashlib.md5(new_settings).hexdigest()}:{len(new_settings)}:{SETTINGS}\n'.encode()
        (dst/'Manifest').write_bytes(b''.join(lines))
        compress_tree_tarball(str(dst),str(slim))
    mres,mdirs=res_unpack(slim.read_bytes()); assert tracked(mres)==set(files) and all(mres[k]==v for k,v in files.items())
    old_paths={x.split(':',3)[3] for x in old_manifest.decode().splitlines() if x.startswith('F:')}; assert old_paths==set(files)
    arr=[]; header=['/* Generated; expected card contents. */','static const SwitchPackage packages[] = {']
    for idx,(version,folder,firm,res,image) in enumerate(zip(VERSION,FOLDER,(sf,mf),(sf_res,slim.read_bytes()),images)):
        rel='update/'+folder; src=dict(zip(NAMES,(offline_manifest(meta,version),stock['updater.bin'],firm,res)))
        tree(ROOT/'card'/rel,src,())
        row={'version':version,'folder':folder,'cpu1_bytes':len(image),'cpu1_sha256':sha(image),'files':{}}
        header.extend(['    {', f'        .directory = "/ext/{rel}",', f'        .manifest = "/ext/{rel}/update.fuf",','        .files = {'])
        for name,val in src.items():
            h=hashlib.sha256(val); row['files'][name]={'size':len(val),'sha256':h.hexdigest()}
            header.extend([f'            {{"{name}", {len(val)},', '             {'+', '.join(f'0x{x:02x}' for x in h.digest())+'}},'])
        arr.append(row);header.extend(['        },','    },'])
    (ROOT/'switch-src/pinned_packages.inc').write_text('\n'.join(header+['};','']))
    (ROOT/'packages.json').write_text(json.dumps(arr,indent=2)+'\n')
    for r in arr:
        n=r['cpu1_bytes']; print(f'{r["version"]}: {n} bytes, free {LIMIT-BASE-n}, CPU1 pages {(n+4095)//4096}, SHA256 {r["cpu1_sha256"]}')
    print(f'Gain {len(images[0])-len(images[1])} bytes; FAP API {API}, original table {api_table} bytes, {len(imports)} imports in Menu Settings.')
    print(f'{len(mres)} base resource files including Manifest; only Main Menu Settings changed (+new Manifest).')

def finish(fw):
    stock,meta=stock_input(); b=fw/'build/f7-firmware-C'
    sp=b/'.extapps/menu_switch_1688.fap'; switch=sp.read_bytes(); sw_import=imports_and_meta(switch,exports(fw),'Menu Switch')
    assert 'loader_enqueue_launch' in sw_import and not any(n.startswith(('mbedtls_','furi_hal_flash_','furi_hal_rtc_set','update_operation_','storage_file_write','furi_hal_power_reset')) for n in sw_import)
    debug=ELFFile(io.BytesIO((b/'.extapps/menu_switch_1688_d.elf').read_bytes())); fap=ELFFile(io.BytesIO(switch))
    for section in ('.text','.rodata','.data'): assert debug.get_section_by_name(section).data()==fap.get_section_by_name(section).data()
    tree(ROOT/'card',{APP:switch},())
    extra={str(p.relative_to(ROOT/'card')):p.read_bytes() for p in (ROOT/'card').rglob('*') if p.is_file()}
    assert len(extra)==9
    slim=(ROOT/'menu-resources.ths').read_bytes(); base,dirs=res_unpack(slim)
    assert not set(base)&set(extra) and APP not in tracked(base)
    # Deliberately keep persistent user-level files out of the updater's cleanup Manifest.
    # The upstream unpacker still extracts every resource entry.
    with tempfile.TemporaryDirectory() as t:
        tmp=Path(t); assets=tmp/'assets'; assets.mkdir(); update=tmp/'ota'; update.mkdir(); tree(assets,base|extra,dirs)
        compress_tree_tarball(str(assets),str(update/'resources.ths'))
        outer_fuf=stock['update.fuf'].replace(b'Info: 1688\n',b'Info: 1688-m2s\n',1)
        assert kv(outer_fuf)==meta|{'Info':VERSION[1]}
        tree(update, {k:v for k,v in stock.items() if k not in ('firmware.dfu','resources.ths','update.fuf')}|{'update.fuf':outer_fuf, 'firmware.dfu':(b/'firmware.dfu').read_bytes()},())
        with ARCHIVE.open('wb') as physical:
            with gzip.GzipFile(filename='',mode='wb',fileobj=physical,compresslevel=9,mtime=0) as encoded:
                with tarfile.open(fileobj=encoded,mode='w',format=tarfile.USTAR_FORMAT) as tar:
                    tar.add(update,arcname='f7-update-1688-m2s',filter=tar_sanitizer_filter)
    check=outer(ARCHIVE,'f7-update-1688-m2s')
    assert all(check[k]==stock[k] for k in ('radio.bin','updater.bin','splash.bin'))
    assert kv(check['update.fuf'])==meta|{'Info':VERSION[1]}
    assert dfu(check['firmware.dfu'])==(b/'firmware.bin').read_bytes()
    resources,rd=res_unpack(check['resources.ths']); assert resources==base|extra and tracked(resources)==set(base)-{'Manifest'}
    states=[resources]; rows=json.loads((ROOT/'packages.json').read_text())
    for row in rows:
        path='update/'+row['folder']+'/'
        sub={key:resources[path+key] for key in NAMES}
        assert sha(dfu(sub['firmware.dfu']))==row['cpu1_sha256'] and sub['updater.bin']==stock['updater.bin']
        k=kv(sub['update.fuf']); assert list(k)==['Filetype','Version','Info','Target','Loader','Loader CRC','Firmware','Radio','Radio address','Radio version','Radio CRC','Resources']
        assert k==kv(offline_manifest(meta,row['version'])) and k['Radio']==''
        assert all(len(val)==row['files'][key]['size'] and sha(val)==row['files'][key]['sha256'] for key,val in sub.items())
        subres,subdirs=res_unpack(sub['resources.ths']); assert tracked(subres)==set(subres)-{'Manifest'}
        assert not set(subres)&set(extra); states.append(subres)
    # Model normal updater cleanup/reinstall (directories are removed only if empty).
    # Preserve the untracked app and packages across both moves; validate target settings bytes.
    sd=resources.copy()
    for idx in (1,2,1,2):
        for old in tracked(sd): sd.pop(old)
        sd.update(states[idx]); assert all(sd[key]==val for key,val in extra.items())
        assert sd[SETTINGS]==states[idx][SETTINGS]
    region=bytearray(b'\xff'*(LIMIT-BASE))
    for image in (dfu(stock['firmware.dfu']),dfu(check['firmware.dfu']),dfu(stock['firmware.dfu']),dfu(check['firmware.dfu'])):
        for i in range(0,len(image),4096): region[i:i+4096]=image[i:i+4096].ljust(4096,b'\xff')
        assert region[:len(image)]==image
    print(f'{ARCHIVE.name}: {ARCHIVE.stat().st_size} bytes, SHA256 {sha(ARCHIVE.read_bytes())}')
    print(f'OTA: 6 normal files; intact updater, radio, splash; {len(resources)} files in resources, {len(extra)} persistent additions.')
    print(f'Switch: {len(switch)} B on microSD, {len(sw_import)} exported imports, {sum(map(len,extra.values()))} B on microSD for the set.')
    print('Two swaps: reference CPU1 page images and microSD resource installation/cleanup model verified.')

if __name__=='__main__':
    parser=argparse.ArgumentParser(description='Assemble the paired F7 test update on Unleashed dev 1688.')
    parser.add_argument('stage', choices=('stage','finish'))
    parser.add_argument('firmware', type=Path, help='patched firmware checkout with F7 release build')
    parser.add_argument('out', type=Path, help='working directory containing flipper-z-f7-update-1688-stock.tgz and switch-src/')
    args=parser.parse_args()
    ROOT=args.out.resolve()
    ARCHIVE=ROOT/'flipper-z-f7-update-1688-m2s.tgz'
    {'stage':stage,'finish':finish}[args.stage](args.firmware.resolve())
