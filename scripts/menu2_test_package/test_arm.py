#!/usr/bin/env python3
"""Run the built ARM app with mocked device services, real card bytes and real SHA-256."""
import json, struct, sys
from pathlib import Path
from elftools.elf.elffile import ELFFile
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_THUMB, UC_MODE_MCLASS, UC_HOOK_CODE
from unicorn.arm_const import *

elf_name, card, table = map(Path, sys.argv[1:])
rows=json.loads(table.read_text())
files={f'/ext/update/{r["folder"]}/{n}': (card/'update'/r['folder']/n).read_bytes()
       for r in rows for n in r['files']}
pack=lambda v: struct.pack('<I',v)
uint=lambda s: struct.unpack('<I',s)[0]
base,ram,api,sp,ret = 0x100000,0x200000,0x300000,0x207000,0x301000

def run(active=0, choose=None, damaged=None, mode='bit', power=82, sfsa=215, expected=None, commit='9d2de5d5', ext_free=32<<20, int_free=32<<20, sd_error=0, bootmode=0):
    mu=Uc(UC_ARCH_ARM,UC_MODE_THUMB|UC_MODE_MCLASS)
    for addr,size in [(base,0x10000),(ram,0x10000),(api,0x3000),(0x58004000,0x1000)]: mu.mem_map(addr,size)
    latched=sfsa
    mu.mem_write(0x58004080,pack(latched))
    syms={}; hooks={}; n=0
    with elf_name.open('rb') as f:
        elf=ELFFile(f); tab=elf.get_section_by_name('.symtab')
        for sec in elf.iter_sections():
            if sec.name in ('.text','.rodata','.data'): mu.mem_write(base+sec['sh_addr'],sec.data())
        for sec in elf.iter_sections():
            if sec.name not in ('.rel.text','.rel.rodata','.rel.data'): continue
            dest=elf.get_section(sec['sh_info'])['sh_addr']
            for rel in sec.iter_relocations():
                assert rel['r_info_type']==2
                a=base+dest+rel['r_offset']; s=tab.get_symbol(rel['r_info_sym'])
                if s['st_shndx']=='SHN_UNDEF':
                    if s.name not in syms:
                        syms[s.name]=(api+2*n)|1;hooks[api+2*n]=s.name;n+=1
                    address=syms[s.name]
                # GNU ARM ET_REL symbols are section-relative, including .rodata.
                if s['st_shndx']!='SHN_UNDEF': address=base+elf.get_section(s['st_shndx'])['sh_addr']+s['st_value']
                mu.mem_write(a, pack(address+uint(mu.mem_read(a,4))))
        entry=base+tab.get_symbol_by_name('menu_switch_app')[0]['st_value']
    mu.mem_write(api,b'\x70\x47'*n)
    calls=[]; records=[]; data=None; offset=0; shown=[]; choices=[(active^1) if choose is None else choose,2]; txt=''; chooser=0
    def getstr(a):
        out=bytearray()
        while (b:=mu.mem_read(a,1))[0]:out.extend(b);a+=1
        return out.decode('ascii')
    def putstr(a,s):mu.mem_write(a,s.encode()+b'\0');return a
    key=None
    def handle(uc,address,size,user):
        nonlocal data,offset,txt,chooser,key
        name=hooks.get(address)
        if name is None: return
        a,b,c,d=[uc.reg_read(r) for r in (UC_ARM_REG_R0,UC_ARM_REG_R1,UC_ARM_REG_R2,UC_ARM_REG_R3)]
        value=0
        if name=='furi_record_open': records.append(getstr(a));value=ram+0x400
        elif name=='furi_record_close': records.remove(getstr(a))
        elif name=='furi_hal_version_get_hw_target': value=7
        elif name in ('furi_hal_version_do_i_belong_here','furi_hal_version_get_firmware_version'): value=1
        elif name.startswith('version_get_'):
            strings={'githash':commit,'firmware_origin':'Unleashed','gitbranch':('dev-cfw','m2-local')[active], 'version':('1688','1688-m2s')[active]}
            key=name[12:];value=putstr(ram+0x100+list(strings).index(key)*0x30,strings[key])
        elif name=='power_get_info': uc.mem_write(b,bytes([1])+bytes(43)+bytes([power,90])+b'\0\0')
        elif name=='storage_common_fs_info': uc.mem_write(d,struct.pack('<Q',int_free if getstr(b)=='/int' else ext_free))
        elif name=='storage_sd_status': value=sd_error
        elif name=='furi_hal_rtc_get_boot_mode': value=bootmode
        elif name=='storage_file_open':
            key=getstr(b);data=files.get(key);offset=0
            if data is not None and key==damaged:
                if mode=='bit': data=bytes([data[0]^1])+data[1:]
                if mode=='short': data=data[:-1]
                if mode=='missing': data=None
            value=int(data is not None)
        elif name=='storage_file_size': value=len(data or b'');uc.reg_write(UC_ARM_REG_R1,0)
        elif name=='storage_file_read':
            assert data is not None
            part=data[offset:offset+c];offset+=len(part)
            if mode=='readfail' and key==damaged: part=b''
            if part:uc.mem_write(b,part)
            value=len(part)
        elif name=='storage_file_close': assert data is not None;data=None;value=1
        elif name=='memcmp': value=int(uc.mem_read(a,c)!=uc.mem_read(b,c))
        elif name=='memcpy': uc.mem_write(a,bytes(uc.mem_read(b,c)));value=a
        elif name=='memset': uc.mem_write(a,bytes([b&255])*c);value=a
        elif name=='strcmp': value=int(getstr(a)!=getstr(b))
        elif name=='strcpy': value=putstr(a,getstr(b))
        elif name=='malloc': assert a<=2048;value=ram+0x1000
        elif name=='__wrap_snprintf':
            fmt=getstr(c); extra=uc.reg_read(UC_ARM_REG_SP)
            text=fmt%(getstr(d),getstr(uint(uc.mem_read(extra,4))))
            putstr(a,text[:b-1]);value=len(text)
        elif name=='view_dispatcher_set_event_callback_context': chooser=b
        elif name=='view_dispatcher_run': uc.mem_write(chooser+4,pack(choices.pop(0)))
        elif name=='dialog_message_set_text': txt=getstr(b)
        elif name=='dialog_message_show': shown.append(txt)
        elif name=='loader_enqueue_launch': calls.append((getstr(b),getstr(c),d))
        elif name in ('view_dispatcher_alloc','dialog_message_alloc','submenu_alloc','submenu_get_view','view_port_alloc','storage_file_alloc'):value=ram+0x400
        else:
            assert name.startswith(('view_', 'submenu_', 'dialog_', 'gui_', 'furi_hal_power_')) or name in ('storage_sd_status','storage_file_get_error','storage_file_free','furi_hal_rtc_get_boot_mode','free'),name
        uc.reg_write(UC_ARM_REG_R0,value)
    mu.hook_add(UC_HOOK_CODE,handle,begin=api,end=api+2*n)
    for r,v in [(UC_ARM_REG_SP,sp),(UC_ARM_REG_LR,ret|1),(UC_ARM_REG_R0,0)]: mu.reg_write(r,v)
    mu.emu_start(entry|1,ret, timeout=0, count=600000000)
    assert mu.reg_read(UC_ARM_REG_PC)==ret,hex(mu.reg_read(UC_ARM_REG_PC))
    assert not records and data is None
    if expected is None: assert not calls and shown,(calls,shown)
    elif expected=='exit': assert not calls and not shown,(calls,shown)
    else: assert calls==[('UpdaterApp',f'/ext/update/{rows[expected]["folder"]}/update.fuf',2)] and not shown,(calls,shown)
    return shown

run(active=0,expected=1); print('ARM: stock → Menu 2.0, real bytes of both packages hashed; correct UpdaterApp path queued.',flush=True)
run(active=1,expected=0); print('ARM: Menu 2.0 → stock, real bytes of both packages hashed; correct UpdaterApp path queued.',flush=True)
basepath='/ext/update/menu-switch-stock/'
assert 'update.fuf' in run(damaged=basepath+'update.fuf')[0]
assert 'updater.bin' in run(damaged=basepath+'updater.bin',mode='missing')[0]
assert 'firmware.dfu' in run(damaged=basepath+'firmware.dfu',mode='short')[0]
assert 'update.fuf' in run(damaged='/ext/update/menu-switch-menu2/update.fuf')[0]
assert '50%' in run(power=49)[0]
assert 'Flash layout' in run(sfsa=213)[0]
assert 'other image' in run(choose=0)[0]
assert 'dev 1688 image' in run(commit='deadbeef')[0]
assert '8 KiB' in run(int_free=4096)[0]
assert '16 MiB' in run(ext_free=8<<20)[0]
assert 'microSD card' in run(sd_error=1)[0]
assert 'already pending' in run(bootmode=1)[0]
assert 'updater.bin' in run(damaged=basepath+'updater.bin',mode='readfail')[0]
run(choose=2,expected='exit')
print('ARM: rejected modified source, missing loader, truncated DFU, modified destination, low battery, insufficient SFSA, reinstall of active variant, other firmware, low storage, missing microSD, pending update and failed reads; cancel never queued the updater.')
