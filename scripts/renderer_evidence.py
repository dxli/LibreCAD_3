"""Production renderer evidence validation shared by source and installed checks."""

import hashlib
import re
import struct
import zlib

import validate_renderer_inventory as inventory
from validate_renderer_inventory import read_json, sha256
from renderer_process import validate_scope


SMOKE_REGIONS={'text':(20,15,180,50),'image':(235,25,45,50),'arc':(210,95,25,32),'hatch':(30,180,65,48)}


def validate_production_build(build):
    """Validate embedded identity without requiring the installed app to access Git."""
    if (not isinstance(build,dict) or build.get('schema')!=1 or build.get('kind')!='renderer-build' or
            not isinstance(build.get('gitDirty'),bool) or
            not re.fullmatch(r'[0-9a-f]{40}',build.get('revision','')) or
            not re.fullmatch(r'[0-9a-f]{64}',build.get('inputHash','')) or
            not re.fullmatch(r'[0-9a-f]{64}',build.get('qsbHash','')) or
            not isinstance(build.get('compiler'),str) or not build['compiler'] or
            not re.fullmatch(r'6\.(?:[89]|[1-9][0-9])\.\d+',str(build.get('qt',''))) or
            not isinstance(build.get('options'),dict) or
            set(build['options'])!={'WITH_RHI_RENDERER','WITH_LEGACY_OPENGL_RENDERER','WITH_QT_UI',
                'WITH_LUACMDINTERFACE','WITH_PYTHONSCRIPT','WITH_CAIRO','WITH_UNITTESTS',
                'WITH_RENDERER_TESTS','WITH_RENDERING_UNITTESTS'} or
            any(type(v) is not bool for v in build['options'].values()) or
            build['options']['WITH_RHI_RENDERER'] is not True):
        raise ValueError('Invalid renderer build identity')
    return build


def validate_production_device(device, platform, expected_device=None):
    api='metal' if platform.startswith('MAC-') else 'vulkan'
    expected=expected_device or ('virtual' if api=='metal' else 'software')
    if expected not in ('virtual','software','hardware'):
        raise ValueError('Invalid expected renderer device')
    if (not isinstance(device,dict) or device.get('api')!=api or device.get('device')!=expected or
            not isinstance(device.get('name'),str) or not device['name'] or
            not re.fullmatch(r'[0-9a-f]{64}',str(device.get('shaderHash','')))):
        raise ValueError('Invalid renderer device evidence')
    if api=='metal' and expected=='virtual':
        allowed={('MAC-X64','AppleParavirtAccelerator',0),('MAC-X64','AppleParavirtAccelerator',4),
                 ('MAC-ARM64','AppleParavirtGPU',1)}
        registry=device.get('registryId','')
        if (type(device.get('nativeType')) is not int or
                (platform,device.get('registryClass'),device.get('nativeType')) not in allowed or
                not re.fullmatch(r'[1-9][0-9]{0,19}',str(registry)) or int(registry)>2**64-1):
            raise ValueError('Invalid virtual Metal device identity')
    if api=='metal' and expected=='hardware' and device.get('registryClass') in ('AppleParavirtGPU','AppleParavirtAccelerator'):
        raise ValueError('Virtual Metal cannot qualify as hardware')
    if expected_device is not None:
        native=device.get('nativeType')
        # Virtual Metal has already been checked against the platform and native
        # registry tuple above; Qt reports different types on the two Mac hosts.
        if not (api=='metal' and expected=='virtual'):
            if type(native) is not int or native not in ((1,2,3) if expected=='hardware' else (5,) if expected=='software' else (4,)):
                raise ValueError('Renderer native type differs from requested device')
        if api=='metal' and expected=='hardware' and (not device.get('registryClass') or
                not re.fullmatch(r'[1-9][0-9]{0,19}',str(device.get('registryId',''))) or int(device['registryId'])>2**64-1):
            raise ValueError('Missing native Metal hardware identity')
    return device


def png_geometry_pixels(raw, regions=None):
    """Decode the bounded 8-bit RGB(A) PNG emitted by the widget smoke."""
    if raw[:8]!=b'\x89PNG\r\n\x1a\n':raise ValueError('Invalid PNG signature')
    pos=8;compressed=bytearray();header=None;ended=False
    while pos+12<=len(raw):
        size=int.from_bytes(raw[pos:pos+4],'big');kind=raw[pos+4:pos+8]
        if size>len(raw)-pos-12:raise ValueError('Truncated PNG chunk')
        payload=raw[pos+8:pos+8+size];crc=int.from_bytes(raw[pos+8+size:pos+12+size],'big')
        if zlib.crc32(kind+payload)&0xffffffff!=crc:raise ValueError('Invalid PNG CRC')
        if kind==b'IHDR':
            if header or pos!=8 or size!=13:raise ValueError('Invalid PNG header')
            header=struct.unpack('>IIBBBBB',payload)
        elif kind==b'IDAT':compressed.extend(payload)
        elif kind==b'IEND':
            if size or pos+12!=len(raw):raise ValueError('Invalid PNG end')
            ended=True;break
        pos+=12+size
    if not header or not ended:raise ValueError('Incomplete PNG')
    w,h,depth,color,compression,filtering,interlace=header
    if not (320<=w<=1280 and 240<=h<=960 and abs(w/320-h/240)<0.01) or depth!=8 or color not in (2,6) or (compression,filtering,interlace)!=(0,0,0):
        raise ValueError('Unsupported widget PNG')
    channels=3 if color==2 else 4;stride=w*channels;expected=(stride+1)*h
    decoder=zlib.decompressobj()
    data=decoder.decompress(compressed,expected+1)
    if len(data)!=expected or not decoder.eof or decoder.unused_data or decoder.unconsumed_tail:
        raise ValueError('Invalid PNG payload')
    previous=bytearray(stride);bright=0
    counts={name:0 for name in (regions or {})}
    for y in range(h):
        start=y*(stride+1);mode=data[start];row=bytearray(data[start+1:start+1+stride])
        if mode>4:raise ValueError('Invalid PNG filter')
        for i in range(stride):
            a=row[i-channels] if i>=channels else 0;b=previous[i]
            c=previous[i-channels] if i>=channels else 0
            if mode==1:predict=a
            elif mode==2:predict=b
            elif mode==3:predict=(a+b)//2
            elif mode==4:
                p=a+b-c;pa,pb,pc=abs(p-a),abs(p-b),abs(p-c)
                predict=a if pa<=pb and pa<=pc else b if pb<=pc else c
            else:predict=0
            row[i]=(row[i]+predict)&255
        for i in range(0,stride,channels):
            if min(row[i:i+3])<=160:continue
            bright+=1
            x=i//channels
            for name,(left,top,width,height) in (regions or {}).items():
                if int(left*w/320)<=x<int((left+width)*w/320) and int(top*h/240)<=y<int((top+height)*h/240):
                    counts[name]+=1
        previous=row
    return (bright,counts) if regions is not None else bright


def validate_widget_smoke(report, png, platform, expected_device=None):
    """Check the real widget's backend and native device evidence."""
    data=read_json(report)
    raw=inventory._bounded_bytes(png,16*1024*1024)
    api='metal' if platform.startswith('MAC-') else 'vulkan'
    device=data.get('device',{})
    validate_production_build(data.get('build'))
    validate_production_device(device,platform,expected_device)
    expected=expected_device or ('virtual' if platform.startswith('MAC-') else 'software')
    if (data.get('schema')!=1 or data.get('kind')!='widget-smoke' or data.get('renderer')!=api or
            device.get('api')!=api or device.get('device')!=expected or not device.get('name') or
            not re.fullmatch(r'[0-9a-f]{64}',device.get('shaderHash','')) or
            not isinstance(data.get('geometryPixels'),int) or data['geometryPixels']<20 or
            raw[:8]!=b'\x89PNG\r\n\x1a\n' or len(raw)<33 or raw[12:16]!=b'IHDR' or
            int.from_bytes(raw[16:20],'big')!=data.get('width') or
            int.from_bytes(raw[20:24],'big')!=data.get('height')):
        raise ValueError('Invalid widget smoke evidence')
    bright,regions=png_geometry_pixels(raw,SMOKE_REGIONS)
    if bright<20 or any(count<20 for count in regions.values()) or data.get('regions')!=regions:
        raise ValueError('Widget PNG is missing fixture geometry')
    return dict(report_sha256=sha256(report.read_bytes()),image_sha256=sha256(raw),device=device)


def validate_cli_smoke(path, width=321, height=239):
    raw=inventory._bounded_bytes(path,18+width*height*3)
    if (len(raw)!=18+width*height*3 or raw[2]!=2 or raw[16]!=24 or raw[17]!=0 or
            int.from_bytes(raw[12:14],'little')!=width or int.from_bytes(raw[14:16],'little')!=height or
            sum(1 for i in range(18,len(raw),3) if min(raw[i:i+3])>180)<20):
        raise ValueError('Invalid CLI smoke output or missing document geometry')
    return dict(image_sha256=sha256(raw),width=width,height=height)


INSTALLED_QPAS = {'MAC-ARM64': ('cocoa',), 'MAC-X64': ('cocoa',), 'WIN-X64': ('windows',),
                  'LINUX-X64': ('xcb', 'wayland'), 'LINUX-ARM64': ('xcb', 'wayland')}


def installed_file_digest(path):
    if not path.is_file() or path.is_symlink() or not path.stat().st_size:
        raise ValueError('Missing or linked installed evidence')
    digest=hashlib.sha256()
    with path.open('rb') as stream:
        for chunk in iter(lambda:stream.read(1024*1024),b''):digest.update(chunk)
    return digest.hexdigest()


def installed_render_evidence(directory, widget, platform, device, qpa, revision):
    if (device not in ('hardware', 'software') or qpa not in INSTALLED_QPAS.get(platform, ()) or
            not isinstance(revision, str) or not re.fullmatch(r'[0-9a-f]{40}', revision)):
        raise ValueError('Invalid installed renderer qualification')
    kind='widget' if widget else 'cli'
    report=directory/(kind+'.json');image=directory/('widget.png' if widget else 'cli.tga')
    data=read_json(report)
    if widget:
        evidence=validate_widget_smoke(report,image,platform,device)
        if (data.get('qpa')!=qpa or any(data.get(k) is not True for k in ('exposed','submitted','recreated')) or
                not data['build']['options']['WITH_QT_UI']):
            raise ValueError('Installed widget presentation evidence mismatch')
    else:
        validate_production_build(data.get('build'))
        validate_production_device(data.get('device'),platform,device)
        if (data.get('schema')!=1 or data.get('kind')!='cli-smoke' or data.get('widgetsLoaded') is not False or
                not data['build']['options']['WITH_LUACMDINTERFACE'] or data.get('width')!=321 or data.get('height')!=239):
            raise ValueError('Installed CLI evidence mismatch')
        evidence=dict(report_sha256=sha256(report.read_bytes()),output=validate_cli_smoke(image),device=data['device'])
    if data['build']['revision']!=revision or data['build']['gitDirty']:
        raise ValueError('Installed renderer source evidence mismatch')
    return evidence


def verify_installed_renderer(directory, artifact, revision, platform):
    """Recheck retained output and process evidence against an independently supplied artifact."""
    directory=directory.resolve(strict=True)
    candidates=[k for k in ('widget','cli') if (directory/('installed-'+k+'.json')).is_file()]
    if len(candidates)!=1:raise ValueError('Missing or ambiguous installed renderer record')
    kind=candidates[0];record=read_json(directory/('installed-'+kind+'.json'))
    if (record.get('schema')!=1 or record.get('kind')!='installed-'+kind+'-check' or
            record.get('phase_or_platform_accepted') is not False or record.get('revision')!=revision or
            record.get('platform')!=platform or record.get('artifact_sha256')!=installed_file_digest(artifact)):
        raise ValueError('Installed artifact identity mismatch')
    evidence=installed_render_evidence(directory,kind=='widget',platform,record['expected_device'],record['qpa'],revision)
    process=directory/'process'/'processes.json'
    if evidence!=record.get('evidence') or installed_file_digest(process)!=record.get('process_sha256'):
        raise ValueError('Installed renderer evidence changed')
    status=read_json(process)
    if status.get('launcher_exit_status')!=0 or status.get('launcher_timed_out') is not False:
        raise ValueError('Installed renderer process failed')
    if platform.startswith('LINUX-'):
        validate_scope(status,display_required=False)
    elif status.get('process_group_retired' if platform.startswith('MAC-') else 'all_children_retired') is not True:
        raise ValueError('Installed renderer process cleanup missing')
    return record
