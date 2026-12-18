#!/usr/bin/env python3
"""Run explicit R0 spike or provisional R1 CPU/offscreen contracts, never phase acceptance."""

import argparse
import contextlib
import json
import os
import platform
import re
import shutil
import subprocess
import sys
import tempfile
import time
import xml.etree.ElementTree as ET
from gtest_selection import gtest_discovery, gtest_results, selected_ids, selected_results, without_application_banner
import zlib
from pathlib import Path
import validate_renderer_inventory as inventory

from validate_renderer_inventory import read_json, sha256, validate_failure, validate_report
from renderer_wayland import WestonSession, validate_input_marker
from renderer_process import capture_display, supervise, validate_display_retired, validate_scope, run_command
from renderer_evidence import (
    validate_production_build, validate_production_device, validate_widget_smoke,
    validate_cli_smoke, installed_file_digest, installed_render_evidence, verify_installed_renderer,
    INSTALLED_QPAS,
)


VALIDATION_SETTINGS = '''khronos_validation.validate_core = true
khronos_validation.validate_sync = true
khronos_validation.thread_safety = true
khronos_validation.disables =
khronos_validation.message_id_filter =
khronos_validation.debug_action = VK_DBG_LAYER_ACTION_LOG_MSG
khronos_validation.report_flags = info,warn,error
khronos_validation.log_filename = stdout
khronos_validation.enable_message_limit = false
'''


def validation_inputs(args):
    manifest = getattr(args, 'vulkan_validation_manifest', None)
    library = getattr(args, 'vulkan_validation_library', None)
    if manifest is None and library is None:
        return None
    if sys.platform != 'linux' or args.backend != 'vulkan' or not manifest or not library:
        raise ValueError('Vulkan validation requires Linux Vulkan and both manifest/library paths')
    manifest, library = manifest.resolve(strict=True), library.resolve(strict=True)
    layer = read_json(manifest)['layer']
    declared = Path(layer['library_path'])
    resolved = (manifest.parent / declared).resolve()
    if (layer['name'] != 'VK_LAYER_KHRONOS_validation' or layer['type'] != 'GLOBAL' or
            library.name != 'libVkLayer_khronos_validation.so' or
            (resolved != library and (declared.name != str(declared) or declared.name != library.name))):
        raise ValueError('Validation manifest does not identify the declared Khronos library')
    return {'manifest': str(manifest), 'manifest_sha256': sha256(manifest.read_bytes()),
            'library': str(library), 'library_sha256': sha256(library.read_bytes()),
            'api_version': layer['api_version']}


def validation_environment(profile, directory, base):
    # Scope settings to the application, not Weston/Xvfb or the user's Vulkan setup.
    env = {key: value for key, value in base.items()
           if (not key.startswith('VK_') or key in ('VK_DRIVER_FILES', 'VK_ICD_FILENAMES'))
           and key not in ('LD_DEBUG_OUTPUT', 'LD_PRELOAD')}
    library = Path(profile['library'])
    settings = directory / 'vk_layer_settings.txt'
    settings.write_text(VALIDATION_SETTINGS)
    env.update(VK_INSTANCE_LAYERS='VK_LAYER_KHRONOS_validation',
               VK_LAYER_PATH=str(Path(profile['manifest']).parent),
               VK_LAYER_SETTINGS_PATH=str(settings.resolve()), VK_LOADER_LAYERS_DISABLE='~implicit~',
               VK_LOADER_DEBUG='layer,error', LD_DEBUG='libs',
               LD_LIBRARY_PATH=os.pathsep.join(filter(None, (str(library.parent), env.get('LD_LIBRARY_PATH')))))
    return env


def validate_vulkan_validation(profile, directory):
    """Check actual app logs, including teardown; no exit/pixel result overrides a VUID."""
    if profile is None:
        return None
    for name in ('manifest', 'library'):
        if sha256(Path(profile[name]).read_bytes()) != profile[name + '_sha256']:
            raise ValueError('Vulkan validation input changed: ' + name)
    settings = directory / 'vk_layer_settings.txt'
    if settings.read_text() != VALIDATION_SETTINGS:
        raise ValueError('Vulkan validation settings changed')
    logs = {name: (directory / name).read_bytes() for name in ('stdout.log', 'stderr.log')}
    text = '\n'.join(raw.decode(errors='replace') for raw in logs.values())
    errors = re.findall(r'[^\n]*(?:VUID-|SYNC-|Validation Error|Validation Warning|ERROR\s*\|)[^\n]*', text, re.IGNORECASE)
    if errors:
        raise ValueError('Vulkan validation error: ' + errors[0][:1000])
    loaded = {str(Path(path.strip()).resolve(strict=True)) for path in
              re.findall(r'calling init:\s+([^\n]*libVkLayer_khronos_validation\.so)', text)}
    instances = re.findall(r'Insert instance layer "VK_LAYER_KHRONOS_validation" \(([^\n]+)\)', text)
    devices = re.findall(r'Inserted device layer "VK_LAYER_KHRONOS_validation" \(([^\n]+)\)', text)
    layers = re.findall(r'(?:Insert instance|Inserted device) layer "([^"\r\n]+)" \([^\r\n]+\)', text)
    # Older validation layers print a settings-file line and omit the _EXT
    # suffix; both spellings describe the same synchronization feature.
    states = re.findall(r'Khronos Validation Layer Active:[ \t]*\r?\n'
                        r'(?:[ \t]*Settings File: Found at ([^\r\n]+) specified by environment variable '
                        r'\(VK_LAYER_SETTINGS_PATH\)\.\r?\n)?'
                        r'[ \t]*Current Enables: ([^\r\n]*)\r?\n[ \t]*Current Disables: ([^\r\n]*)', text)
    def active_sync(enables):
        enables = enables.strip()
        if not re.fullmatch(r'[A-Z][A-Z0-9_]*(?:[ \t]*,[ \t]*[A-Z][A-Z0-9_]*)*\.', enables):
            return False
        tokens = {token.strip() for token in enables[:-1].split(',')}
        return bool(tokens & {'VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION',
                              'VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT'})
    def selected_layer(path):
        # Some loaders report only the basename, while LD_DEBUG above binds
        # the actual initialized library to one exact configured absolute path.
        return path == Path(profile['library']).name or str(Path(path).resolve(strict=True)) == profile['library']
    if (loaded != {profile['library']} or not instances or not devices or
            len(states) != len(instances) or len(states) != text.count('Khronos Validation Layer Active:') or
            any(name != 'VK_LAYER_KHRONOS_validation' for name in layers) or
            any(not selected_layer(path) for path in instances + devices) or
            any((path and str(Path(path).resolve(strict=True)) != str(settings.resolve(strict=True))) or
                not active_sync(enables) or disables.strip() != 'None.' for path, enables, disables in states)):
        raise ValueError('Missing/foreign Vulkan validation layer, active synchronization checks or unfiltered core checks')
    return {**profile, 'profile': 'linux-core-sync-v1', 'settings_sha256': sha256(settings.read_bytes()),
            'log_sha256': {name: sha256(raw) for name, raw in logs.items()},
            'instances': len(instances), 'devices': len(devices), 'errors': 0}


def helper_digests():
    return {"runner_sha256": sha256(Path(__file__).read_bytes()),
            "evidence_helper_sha256": sha256((Path(__file__).parent / "renderer_evidence.py").read_bytes()),
            "gtest_helper_sha256": sha256((Path(__file__).parent / "gtest_selection.py").read_bytes()),
            "validator_sha256": sha256((Path(__file__).parent / "validate_renderer_inventory.py").read_bytes()),
            "wayland_helper_sha256": sha256((Path(__file__).parent / "renderer_wayland.py").read_bytes()),
            "process_helper_sha256": sha256((Path(__file__).parent / "renderer_process.py").read_bytes())}


def without_launcher(argv):
    result, skip = [], False
    for value in argv:
        if skip:
            skip = False
        elif value == '--xvfb-run':
            skip = True
        elif not value.startswith('--xvfb-run='):
            result.append(value)
    if skip:
        raise ValueError('Missing isolated display launcher')
    return result


def native_platform():
    native = {'linux':'LINUX', 'darwin':'MAC', 'win32':'WIN'}.get(sys.platform)
    arch = {'aarch64':'ARM64', 'arm64':'ARM64', 'x86_64':'X64', 'amd64':'X64'}.get(platform.machine().lower())
    if not native or not arch:raise ValueError('Unsupported native source platform/architecture')
    if sys.platform == 'darwin':
        import ctypes
        import errno
        value, size = ctypes.c_int(), ctypes.c_size_t(ctypes.sizeof(ctypes.c_int))
        libc = ctypes.CDLL(None,use_errno=True)
        status = libc.sysctlbyname(b'sysctl.proc_translated',ctypes.byref(value),ctypes.byref(size),None,0)
        if (status == 0 and (value.value != 0 or size.value != ctypes.sizeof(value))) or (status != 0 and ctypes.get_errno() != errno.ENOENT):
            raise ValueError('R1 native tuple rejects translated/unknown Mac execution')
    return '{}-{}'.format(native,arch)


# Source/offscreen regression IDs, not R2 requirements or acceptance. Virtual
# Metal is permitted here only through the existing R1 source configuration.
RHI_SOURCE_SMOKE_IDS = frozenset({
    'RenderBuildTest.AnalyticLineAntialiasUsesBoundedSubpixelCoverage',
    'RenderBuildTest.TessellatedStrokeBoundaryFeathersAndResolvesOnce',
    'RenderBuildTest.TessellatedStrokeCapsDashesAndCurvesKeepBoundaryCoverage',
    'RenderBuildTest.FillBoundaryCoverageFeathersEdgesAndHole',
    'RenderBuildTest.GradientFillUsesStraightAlphaInterpolation',
    'RenderBuildTest.UnionCoverageBlendsOnceAndPreservesDrawOrder',
    'RenderBuildTest.RecordedStrokePreparationRendersEachCommandOnceInOrder',
    'RenderBuildTest.RecordedFillAndStrokePreserveHoleAndOrder',
    'RenderBuildTest.HatchMaskClipsAndResolvesCoverage',
    'RenderBuildTest.HatchMaskConcaveHoleUsesActualIntersection',
    'RenderBuildTest.HatchMaskEmptyIsNoOp',
    'RenderBuildTest.OrderedCoverageAllowsMixedIndexedAndNonIndexedRanges',
    'RenderBuildTest.UnionCoverageRecyclesStencilWithoutErasingColor',
    'RenderBuildTest.CoverageTargetRecreationAndLegacyRecovery',
    'RenderBuildTest.TerminalFailuresReleaseAndRecreate',
    'RenderBuildTest.DefaultPathValuesAreSafe',
    'RenderBuildTest.TexturedDrawsPreserveOrientationAlphaAndOrder',
    'RenderBuildTest.TextPainterRendersRetainedGlyphsInOrder',
    'RenderCadTextIntegration.CadTextAlignmentAndRotatedMText',
    'RenderCadTextIntegration.DimensionFamiliesRenderTextAndGeometry',
})
RHI_REQUIRED_INPUTS = frozenset({
    'lcviewernoqt/viewersettings.cpp', 'lcviewernoqt/viewersettings.h', 'lcviewernoqt/fontdirectory.h',
    'lcviewernoqt/painters/opengl/resources/res.cpp.in', 'lcviewernoqt/painters/opengl/resources/res.h',
    'lcviewernoqt/painters/opengl/renderer.cpp',
    'lcrenderer/rhi/renderer.cpp', 'lcrenderer/rhi/api.h', 'lcrenderer/rhi/deviceinfo.h', 'lcrenderer/rhi/renderstats.h', 'lcrenderer/rhi/device.cpp', 'lcrenderer/rhi/executor.cpp',
    'lcrenderer/rhi/buildidentity.cpp', 'lcrenderer/rhi/buildidentity.h',
    'lcrenderer/rhi/tests/production-build.json.in',
    'lcrenderer/rhi/executor_p.h',
    'lcrenderer/rhi/shader.cpp', 'lcrenderer/rhi/shader_p.h', 'lcrenderer/rhi/device_p.h',
    'lcrenderer/rhi/tests/buildtest.cpp', 'lcrenderer/rhi/tests/apiheadercheck.cpp', 'lcrenderer/rhi/tests/faults_p.h', 'lcrenderer/rhi/tests/provenance.h',
    'lcrenderer/rhi/tests/applicationtest.cpp', 'lcrenderer/rhi/tests/nativefixture.h',
    'lcrenderer/rhi/tests/texttest.cpp',
    'lcrenderer/rhi/tests/imagetest.cpp',
    'lcrenderer/rhi/tests/clitest.cpp', 'luacmdinterface/main.cpp', 'luacmdinterface/loadedwidgets.h',
    'luacmdinterface/CMakeLists.txt',
    'lcUI/lcadviewer.cpp', 'lcUI/lcadviewer.h', 'lcUI/renderersmoke.cpp', 'lcUI/renderersmoke.h',
    'lcviewernoqt/painters/moduleinventory.h', 'lcviewernoqt/drawables/dragpoints.cpp',
    'lcrenderer/rhi/shaders/triangles.vert', 'lcrenderer/rhi/shaders/triangles.frag',
    'lcrenderer/rhi/shaders/triangles_straight.frag', 'lcrenderer/rhi/CMakeLists.txt',
    'lcrenderer/rhi/shaders/analytic_line.vert', 'lcrenderer/rhi/shaders/analytic_line.frag',
    'lcrenderer/rhi/shaders/coverage_boundary.vert', 'lcrenderer/rhi/shaders/coverage_boundary.frag',
    'lcrenderer/rhi/shaders/image.vert', 'lcrenderer/rhi/shaders/image.frag',
    'lcviewernoqt/painters/renderframe.cpp', 'lcviewernoqt/painters/renderframe.h',
    'lcviewernoqt/painters/imagepixels.h',
    'lcviewernoqt/painters/rendersnapshot.h',
    'lcviewernoqt/painters/coverageboundary.cpp', 'lcviewernoqt/painters/coverageboundary.h',
    'lcviewernoqt/painters/pathfill.cpp', 'lcviewernoqt/painters/pathframe.cpp', 'lcviewernoqt/painters/pathframe.h',
    'lcviewernoqt/painters/recordingadapter.cpp', 'lcviewernoqt/painters/recordingadapter.h',
    'lcviewernoqt/painters/regionpainter.h', 'lcviewernoqt/painters/regiongeometry.cpp',
    'lcviewernoqt/drawitems/lcvhatch.cpp',
    'lcviewernoqt/painters/readback.cpp', 'lcviewernoqt/painters/readback.h',
    'lcviewernoqt/painters/recordingassets.cpp', 'lcviewernoqt/painters/recordingframe.cpp',
    'lcviewernoqt/painters/rendererchoice.h',
    'lcviewernoqt/painters/pathcoverage.cpp', 'lcviewernoqt/painters/pathcoverage.h',
    'lcviewernoqt/painters/pathgradient.cpp', 'lcviewernoqt/painters/pathgradient.h',
    'lcviewernoqt/painters/pathgeometry.cpp', 'lcviewernoqt/painters/pathgeometry_curve.h',
    'lcviewernoqt/painters/pathcap.h', 'lcviewernoqt/painters/pathdash.cpp',
    'lcviewernoqt/painters/pathdash.h', 'lcviewernoqt/painters/pathstroke.h',
    'lcviewernoqt/painters/pathfill.h',
    'lcviewernoqt/painters/pathantialias.cpp', 'lcviewernoqt/painters/pathantialias.h',
    'lcviewernoqt/painters/pathnumeric_p.h', 'lcviewernoqt/painters/pathrecorder.cpp',
    'lcviewernoqt/painters/pathrecorder_curves.cpp', 'lcviewernoqt/painters/pathrecorder_p.h',
    'lcviewernoqt/painters/pathtransform.cpp',
    'lcviewernoqt/painters/pathtransform.h', 'lcviewernoqt/painters/pathcommand.h',
    'lcviewernoqt/painters/pathrecordinglimits.h',
    'lcviewernoqt/painters/pathrecorder.h', 'lcviewernoqt/painters/pathpoint.h',
    'lcviewernoqt/painters/renderlimits.h',
    'lcviewernoqt/painters/pathstroke.cpp',
    'lcviewernoqt/painters/pathoutline.cpp', 'lcviewernoqt/painters/pathoutline.h',
    'lcviewernoqt/painters/geometrycache.h', 'lcviewernoqt/painters/geometrycache.cpp',
    'lcviewernoqt/painters/textunicode.h', 'lcviewernoqt/painters/textunicode.cpp',
    'lcviewernoqt/painters/glyphatlas.h', 'lcviewernoqt/painters/glyphatlas.cpp',
    'lcrenderer/rhi/fontface.cpp', 'lcrenderer/rhi/fontface_p.h',
    'lcrenderer/rhi/textpainter.cpp', 'lcrenderer/rhi/textpainter_p.h',
    'lcrenderer/rhi/widgetrenderer.cpp', 'lcrenderer/rhi/widgetrenderer.h',
    'lcrenderer/rhi/documentpainter.h',
    'lcviewernoqt/documentcanvas.cpp', 'lcviewernoqt/documentcanvas.h', 'lcviewernoqt/lcdrawoptions.h',
    'lcviewernoqt/painters/opengl/resources/fonts/ABeeZee-Regular.otf',
    'lcrenderer/rhi/imageasset.cpp', 'lcrenderer/rhi/imageasset_p.h',
    'lcviewernoqt/painters/pathhatchtile.h', 'lcviewernoqt/painters/hatchtiler.cpp',
})

def rhi_selection(args):
    canvas = getattr(args, 'r4_canvas', False)
    cli = getattr(args, 'r4_cli', False)
    text = getattr(args, 'r3_text', False)
    selection = inventory.select_case_requirements(inventory.validate_case_manifest(), 'R3' if text else 'R4' if canvas or cli else 'R1', args.configuration)
    if text:
        selection=dict(selection,requirements=[r for r in selection['requirements'] if r['dataset'] in ('text','mtext','image')])
        if {(r['dataset'],r['variant']) for r in selection['requirements']} != (
                {('text',v) for v in ('ordinary','empty','limit','latin','supplementary','invalid-utf8',
                 'missing-font','cache-retained','reload','eviction','owner-recreate')} |
                {('mtext',v) for v in ('ordinary','empty','limit')} |
                {('image',v) for v in ('ordinary','empty','limit','mirrored','retained','stale','reload','eviction','owner-recreate')}):
            raise ValueError('R3 assets require all manifest variants')
        if any(r['binding'] != 'proposed-gtest' for r in selection['requirements']):
            raise ValueError('R3 text requires reviewed native test bindings')
    if canvas:
        selection = dict(selection, requirements=[r for r in selection['requirements'] if r['dataset']=='app-canvas-smoke'])
        if {r['variant'] for r in selection['requirements']} != {'ordinary','empty','limit'}:
            raise ValueError('R4 canvas requires all three manifest variants')
    if cli:
        selection = dict(selection, requirements=[r for r in selection['requirements']
            if r['dataset'] in ('cli-lua','cli-python','cli-python-disabled')])
        expected = {'cli-lua', 'cli-python' if selection['configuration']['expected_options']['WITH_PYTHONSCRIPT']
                    else 'cli-python-disabled'}
        if {r['dataset'] for r in selection['requirements']} != expected:
            raise ValueError('R4 CLI requires all matching script cases')
    config = selection['configuration']
    if (config['artifact'] != 'source' or config['mode'] != 'offscreen' or args.mode != 'offscreen' or
            config['platform'] != native_platform() or
            any(config[k] != getattr(args, arg) for k,arg in
                (('backend','backend'),('device','device'),('qpa','expected_qpa'))) or
            args.device not in (('software','hardware') if canvas or cli or text else ('software','hardware','virtual')) or not args.build_dir or not args.provider_prefix or
            args.expect_failure or args.scenario != 'standard' or args.background != 'opaque' or
            args.expected_dpr not in (None, 1)):
        raise ValueError('RHI checks require a matching native source/offscreen tuple, build and provider')
    if args.expected_arch and args.expected_arch.lower() not in (
            ('arm64','aarch64') if config['platform'].endswith('ARM64') else ('x86_64','amd64')):
        raise ValueError('R1 requested architecture differs from the selected native tuple')
    if not canvas and not cli and not text and any(r['binding'] != 'proposed-gtest' or r['dataset'] != 'rhi-build-options' for r in selection['requirements']):
        raise ValueError('R1 selection contains unimplemented execution bindings; no subset may be omitted')
    if canvas and (not config['expected_options']['WITH_QT_UI'] or
                   any(r['binding']!='proposed-runner-check' for r in selection['requirements'])):
        raise ValueError('R4 canvas requires the source UI profile and reviewed runner bindings')
    if cli and (not config['expected_options']['WITH_LUACMDINTERFACE'] or config['expected_options']['WITH_QT_UI'] or
                any(r['binding'] != 'proposed-gtest' for r in selection['requirements'])):
        raise ValueError('R4 CLI requires a GUI-less source CLI profile')
    if args.weston and (sys.platform != 'linux' or args.expected_qpa != 'wayland'):
        raise ValueError('R1 managed compositor requires Linux Wayland')
    return selection


BUILD_INPUT_FLAGS = {'rhi':'WITH_RHI_RENDERER','legacy':'WITH_LEGACY_OPENGL_RENDERER','ui':'WITH_QT_UI',
                     'cli':'WITH_LUACMDINTERFACE','python':'WITH_PYTHONSCRIPT','tests-enabled':'WITH_UNITTESTS'}
BUILD_SOURCE_PATHS = ('CMakeLists.txt','lcviewernoqt/cmake/RendererOptions.cmake','unittest/CMakeLists.txt',
                     'unittest/rendering/buildcontracts.cpp','unittest/rendering/buildcontracts_config.h.in')
BUILD_DISABLED_PACKAGES = ('Qt5','Qt6','OpenGL','GLEW','glew','glfw3','glm','libdxfrw')


def build_selection(args):
    selected=inventory.select_case_requirements(inventory.validate_case_manifest(),'R1',args.configuration)
    config=selected['configuration']
    if (config['platform']!=native_platform() or config['profile']!='cpu' or config['artifact']!='source' or
            any(config[k]!='none' for k in ('backend','device','qpa')) or config['mode']!='cpu' or
            args.app or args.build_dir or args.provider_prefix or args.xvfb_run or args._worker_directory or
            args.weston or args.weston_prefix or args.weston_input_tool or args.icd_manifest or
            args.vulkan_validation_manifest or args.vulkan_validation_library or args.expected_qpa or
            args.backend or args.device or args.mode or args.expect_failure or args.scenario!='standard' or
            args.background!='opaque' or args.expected_dpr is not None):
        raise ValueError('Build contracts require a native source/CPU tuple and fresh owned builds, without graphics arguments')
    if any(r['binding']!='proposed-gtest' or r['dataset']!='cpu-build-options' for r in selected['requirements']):
        raise ValueError('CPU selection contains unimplemented bindings; no subset may be omitted')
    if {r['variant'] for r in selected['requirements']}!={'ordinary','empty','limit'}:
        raise ValueError('CPU build variants changed; implementation review required')
    if args.expected_arch and args.expected_arch.lower() not in (
            ('arm64','aarch64') if config['platform'].endswith('ARM64') else ('x86_64','amd64')):
        raise ValueError('CPU requested architecture mismatch')
    return selected


def build_sdk_options(values):
    result={}
    for value in values:
        key,separator,data=value.partition('=')
        if (not separator or not re.fullmatch(r'[A-Za-z_][A-Za-z0-9_]*',key) or key in result or
                key.startswith(('WITH_','LC_CONAN_WITH_','CMAKE_DISABLE_FIND_PACKAGE_','LC_BUILD_CONTRACT')) or
                key in ('TINYSPLINE_BUILD_EXAMPLES','CMAKE_INSTALL_PREFIX','CMAKE_BUILD_TYPE','CMAKE_CONFIGURATION_TYPES',
                        'CMAKE_HOME_DIRECTORY','CMAKE_RUNTIME_OUTPUT_DIRECTORY','CMAKE_LIBRARY_OUTPUT_DIRECTORY','CMAKE_ARCHIVE_OUTPUT_DIRECTORY') or
                '\0' in data or '\n' in data or '\r' in data):
            raise ValueError('Invalid, duplicate or fixture-owned CMake option: '+key)
        result[key]=data
    return result


def build_case_options(row,selected,dataset):
    options=dict(selected['configuration']['expected_options'],WITH_PERSISTENCE=False,WITH_DOCUMENTATION=False,
                 WITH_LIBOPENCAD=False,WITH_COVERAGE=False,TINYSPLINE_BUILD_EXAMPLES=False)
    inputs=dataset[row['variant']]['inputs']
    for key,typed in inputs.items():
        if key not in BUILD_INPUT_FLAGS or typed['type']!='boolean' or typed['unit']!='none' or type(typed['value']) is not bool:
            raise ValueError('Unconsumed/invalid CPU build input')
        options[BUILD_INPUT_FLAGS[key]]=typed['value']
    return options


def build_contract_results(directory,selected):
    discovered=gtest_discovery(inventory._bounded_bytes(directory/'discovery/stdout.log',2*1024*1024))
    tests=gtest_results(inventory._bounded_bytes(directory/'tests/tests.xml',8*1024*1024),discovered)
    required={r['test']:r for r in selected['requirements']}
    if set(tests)!=required.keys():raise ValueError('CPU contract discovery/execution must contain every selected native ID exactly')
    corpus=inventory.read_json(inventory.REPO_ROOT/selected['fixtures']['contracts']['path'])['datasets']['cpu-build-options']
    arch='arm64' if selected['configuration']['platform'].endswith('ARM64') else 'x86_64'
    observations={};compiled=None
    for name,row in required.items():
        props=tests[name]
        if (props.get('build_case')!=row['id'] or props.get('build_fixture_sha256')!=selected['fixtures']['contracts']['sha256'] or
                props.get('build_arch')!=arch or props.get('host_arch')!=arch):
            raise ValueError('CPU case/fixture/architecture identity mismatch')
        source=props.get('build_sources','')
        expected=''.join(sha256((inventory.REPO_ROOT/p).read_bytes())+'  '+p+'\n' for p in BUILD_SOURCE_PATHS)
        if source!=expected or compiled not in (None,source):raise ValueError('CPU test source differs from current compiled inputs')
        compiled=source
        actual=inventory._json_bytes(props.get('build_observations','').encode())
        assertions=corpus[row['variant']]['assertions']
        expected={a['observed']:a['expected']['value'] for a in assertions}
        if json.dumps(actual,sort_keys=True)!=json.dumps(expected,sort_keys=True):raise ValueError('CPU observation violates existing fixture')
        observations[row['id']]=actual
    return dict(configuration_id=selected['configuration_id'],configuration=selected['configuration'],
        manifest_sha256=selected['manifest_sha256'],required_ids=sorted(r['id'] for r in required.values()),
        discovered_ids=discovered,executed_ids=sorted(tests),observations=observations,compiled_sources=compiled)


def build_test_artifact(build):
    reply=build/'.cmake/api/v1/reply';indices=list(reply.glob('index-*.json'))
    if len(indices)!=1:raise ValueError('Missing/ambiguous fresh CMake File API index')
    index=read_json(indices[0]);ref=index['reply']['client-renderer-build']['codemodel-v2']['jsonFile']
    def resolve(name):
        if Path(name).name!=name:raise ValueError('Escaping File API reference')
        return read_json(reply/name)
    model=resolve(ref);configs=[c for c in model['configurations'] if c['name']=='Release']
    if len(configs)!=1:raise ValueError('Missing/ambiguous Release codemodel')
    targets=[r for r in configs[0]['targets'] if r['name']=='lcbuildcontracttest']
    if len(targets)!=1:raise ValueError('CPU build-contract target missing')
    target=resolve(targets[0]['jsonFile'])
    name='lcbuildcontracttest'+('.exe' if sys.platform=='win32' else '')
    artifacts=[(build/a['path']).resolve() for a in target['artifacts'] if Path(a['path']).name==name]
    if len(artifacts)!=1 or not artifacts[0].is_relative_to(build.resolve()):raise ValueError('Foreign/ambiguous CPU test executable')
    return artifacts[0]


def expected_build_rejection(xml, test, diagnostic):
    data=inventory._bounded_bytes(xml,2*1024*1024)
    if re.search(br'<!\s*(?:DOCTYPE|ENTITY)\b',data):raise ValueError('DTD in native rejection XML')
    root=ET.fromstring(data);cases=root.findall('.//testcase');groups=root.findall('testsuite')
    if (root.tag!='testsuites' or len(groups)!=1 or
            any(groups[0].get(k)!=v for k,v in dict(tests='1',failures='1',disabled='0',errors='0',skipped='0').items()) or
            root.get('tests')!='1' or root.get('failures')!='1' or root.get('disabled')!='0' or root.get('errors')!='0' or
            len(cases)!=1 or cases[0].get('classname','')+'.'+cases[0].get('name','')!=test or
            cases[0].get('status')!='run' or cases[0].get('result')!='completed' or root.findall('.//skipped') or
            not cases[0].findall('failure') or diagnostic not in ''.join(''.join(f.itertext()) for f in cases[0].findall('failure'))):
        raise ValueError('Missing/mismatched native build corruption rejection')


def build_corruption_probes(directory,selected,app,step):
    """Controlled mutations of our own artifacts, restored byte-for-byte after each test."""
    by_variant={r['variant']:r['test'] for r in selected['requirements']}
    ordinary=directory/'ordinary';status=read_json(ordinary/'result.json')
    trace=ordinary/('trace.jsonl' if status['trace_format']=='json-v1' else 'stderr.log')
    if status['trace_format']=='json-v1':
        injection=(json.dumps(dict(cmd='find_package',args=['Qt6']))+'\n').encode()
    else:injection=b'contract-fixture.cmake(1):  find_package(Qt6 QUIET )\n'
    reply=directory/'empty/build/.cmake/api/v1/reply'
    index=read_json(next(reply.glob('index-*.json')))
    model_path=reply/index['reply']['client-renderer-build']['codemodel-v2']['jsonFile']
    model=read_json(model_path)
    target=next(t for c in model['configurations'] if c['name']=='Release' for t in c['targets'] if t['name']=='lckernel')
    graph=reply/target['jsonFile'];changed=read_json(graph)
    changed.setdefault('link',{}).setdefault('commandFragments',[]).append(dict(fragment='-lQt6Gui',role='libraries'))
    probes=[('qt-trace','ordinary',trace,trace.read_bytes()+injection,'qt-discovery-count'),
        ('gpu-graph','empty',graph,(json.dumps(changed)+'\n').encode(),'gpu-target-count'),
        ('host-diagnostic','limit',directory/'limit/stderr.log',
         (directory/'limit/stderr.log').read_bytes().replace(b'[no-renderer-for-host]',b'[other-host-error]'),'diagnostic'),
        ('fixture-copy','ordinary',directory/'ordinary/build/unittest/renderer-build-contracts.json',
         (directory/'ordinary/build/unittest/renderer-build-contracts.json').read_bytes()+b' ',
         'Fixture differs from the configured copy')]
    duplicate=read_json(model_path)
    release=next(c for c in duplicate['configurations'] if c['name']=='Release')
    release['targets'].append(target)
    probes.append(('duplicate-target-id','empty',model_path,(json.dumps(duplicate)+'\n').encode(),
        'Duplicate/misbound File API target'))
    # VS repeats genuine predefined utilities per subproject. Reject spoofed
    # compiled utilities while retaining all ordinary target identity checks.
    for ref in next(c for c in model['configurations'] if c['name']=='Release')['targets']:
        if ref['name']=='ALL_BUILD':
            utility=reply/ref['jsonFile'];data=read_json(utility)
            data['compileGroups']=[dict(language='CXX')]
            probes.append(('compiled-generator-utility','empty',utility,(json.dumps(data)+'\n').encode(),
                'Unexpected predefined File API target'))
            break
    results=[]
    for name,variant,file,mutation,diagnostic in probes:
        raw=file.read_bytes();where=directory/'negative'/name
        where.mkdir(parents=True)
        (where/'original.bin').write_bytes(raw);(where/'mutated.bin').write_bytes(mutation)
        try:
            file.write_bytes(mutation)
            step([str(app),'--gtest_filter='+by_variant[variant],'--gtest_output=xml:'+str(where/'tests.xml')],where,1)
            expected_build_rejection(where/'tests.xml',by_variant[variant],diagnostic)
            results.append(dict(id=name,native_test=by_variant[variant],diagnostic=diagnostic,
                original_sha256=sha256(raw),mutated_sha256=sha256(mutation),xml_sha256=sha256((where/'tests.xml').read_bytes())))
        finally:
            file.write_bytes(raw)
            if file.read_bytes()!=raw:raise ValueError('Failed to restore owned build corruption fixture')
    return results


def cmake_version(cmake):
    # A cold Windows runner can delay even --version. Retry this read-only
    # probe once, retaining the same per-attempt limit and all build deadlines.
    for attempt in range(2):
        try:
            return subprocess.check_output([str(cmake),'--version'],text=True,timeout=10)
        except subprocess.TimeoutExpired:
            if attempt:raise


def run_build_contracts(args):
    selected=build_selection(args);helpers=helper_digests()
    sdk=build_sdk_options(args.cmake_option);overrides={v:{} for v in ('ordinary','empty','limit')}
    for value in args.case_cmake_option:
        variant,separator,option=value.partition(':')
        if not separator or variant not in overrides:raise ValueError('Unknown case-specific SDK option')
        record=build_sdk_options([option]);key=next(iter(record))
        if key in overrides[variant]:raise ValueError('Duplicate case-specific SDK option')
        overrides[variant].update(record)
    cmake=Path(args.cmake or shutil.which('cmake') or '').resolve(strict=True)
    version=cmake_version(cmake)
    match=re.match(r'cmake version (\d+)\.(\d+)\.',version)
    if not match or tuple(map(int,match.groups()))<(3,15):raise ValueError('Build cases require the project CMake 3.15 floor')
    trace_format=args.trace_format
    if trace_format=='auto':trace_format='json-v1' if tuple(map(int,match.groups()))>=(3,17) else 'human'
    if trace_format=='json-v1' and tuple(map(int,match.groups()))<(3,17):raise ValueError('JSON trace requires CMake 3.17; use human/auto')
    revision=subprocess.check_output(['git','rev-parse','HEAD'],cwd=inventory.REPO_ROOT,text=True).strip()
    if args.expected_revision not in (None,revision):raise ValueError('CPU source revision mismatch')
    corpus=read_json(inventory.REPO_ROOT/selected['fixtures']['contracts']['path'])['datasets']['cpu-build-options']
    sources={p:sha256((inventory.REPO_ROOT/p).read_bytes()) for p in BUILD_SOURCE_PATHS}
    args.report_dir.mkdir(parents=True,exist_ok=True)
    directory=Path(tempfile.mkdtemp(prefix='build-',dir=args.report_dir)).resolve()
    deadline=time.monotonic()+args.timeout;commands=[];records={}
    env={k:v for k,v in os.environ.items() if not k.startswith('GTEST_') and k not in
         ('DISPLAY','XAUTHORITY','WAYLAND_DISPLAY','WAYLAND_SOCKET')}
    def step(command,where,expected=0):
        where.mkdir(parents=True,exist_ok=True)
        remaining=deadline-time.monotonic()
        if remaining<=0:raise ValueError('CPU build-contract deadline expired; logs in '+str(directory))
        # Equal coarse Windows ticks can round (start + cap) - start above cap.
        record=run_command(command,where,min(args.timeout,remaining),env,expected_exit=expected)
        commands.append(record);return record
    for row in sorted(selected['requirements'],key=lambda r:r['variant']):
        variant=row['variant'];case=directory/variant;build=case/'build'
        query=build/'.cmake/api/v1/query/client-renderer-build';query.mkdir(parents=True)
        (query/'codemodel-v2').touch()
        options=build_case_options(row,selected,corpus)
        command=[str(cmake),'-S',str(inventory.REPO_ROOT),'-B',str(build),'-DCMAKE_BUILD_TYPE=Release',
            '-DCMAKE_CONFIGURATION_TYPES=Release','-DCMAKE_INSTALL_PREFIX='+str(case/'stage'),
            '--trace-expand']
        if trace_format=='json-v1':command+=['--trace-format=json-v1','--trace-redirect='+str(case/'trace.jsonl')]
        if args.generator:command+=['-G',args.generator]
        command+=['-D'+k+'='+v for k,v in dict(sdk,**overrides[variant]).items()]
        command+=['-D'+k+':BOOL='+('ON' if v else 'OFF') for k,v in options.items()]
        command+=['-DCMAKE_DISABLE_FIND_PACKAGE_'+p+'=ON' for p in BUILD_DISABLED_PACKAGES]
        record=step(command,case,1 if row['expect']=='diagnostic' else 0)
        records[variant]=dict(exit_code=record['launcher_exit_status'],trace_format=trace_format)
        (case/'result.json').write_text(json.dumps(records[variant],indent=2)+'\n')
    ordinary=directory/'ordinary/build'
    step([str(cmake),'--build',str(ordinary),'--config','Release','--target','lcbuildcontracttest','--parallel','4'],directory/'compile')
    app=build_test_artifact(ordinary);binary=sha256(app.read_bytes());env['LC_BUILD_CONTRACT_RUN']=str(directory)
    step([str(app),'--gtest_list_tests'],directory/'discovery')
    found=gtest_discovery((directory/'discovery/stdout.log').read_bytes())
    if set(found)!={r['test'] for r in selected['requirements']}:raise ValueError('Native build-contract suite missing or changed')
    testdir=directory/'tests'
    step([str(app),'--gtest_output=xml:'+str(testdir/'tests.xml')],testdir)
    result=build_contract_results(directory,selected)
    rejections=build_corruption_probes(directory,selected,app,step)
    if build_contract_results(directory,selected)!=result:raise ValueError('Positive build evidence changed after corruption probes')
    if (helper_digests()!=helpers or build_selection(args)!=selected or sha256(app.read_bytes())!=binary or
            {p:sha256((inventory.REPO_ROOT/p).read_bytes()) for p in sources}!=sources):
        raise ValueError('CPU build inputs/helper/binary changed during execution')
    artifacts={str(p.relative_to(directory)):sha256(p.read_bytes()) for p in directory.rglob('*') if p.is_file() and
        (p.suffix in ('.json','.jsonl','.log','.xml') or p.name=='CMakeCache.txt') and not p.is_symlink()}
    evidence=dict(schema_version=1,evidence_kind='r1-cpu-build-contract-runner',phase_or_platform_accepted=False,
        **helpers,build_contracts=result,expected_rejections=rejections,source_revision=revision,source_sha256=sources,commands=commands,
        app=str(app),app_sha256=binary,cmake=str(cmake),cmake_sha256=sha256(cmake.read_bytes()),
        cmake_version=version.strip(),trace_format=trace_format,
        host=dict(system=platform.system(),release=platform.release(),machine=platform.machine()),artifacts_sha256=artifacts)
    (directory/'checks.json').write_text(json.dumps(evidence,indent=2)+'\n')
    print('R1 CPU build contracts: PASS ({} native IDs); {}'.format(len(found),directory))
    return directory


def source_worker_argv(argv,args):
    result=[];skip=False
    for value in argv:
        if skip:skip=False;continue
        if value in ('--build-source','--library-matrix'):continue
        if value in ('--cmake','--generator','--cmake-option','--case-cmake-option','--library-group','--library-profile'):skip=True;continue
        if value.startswith(('--cmake=','--generator=','--cmake-option=','--case-cmake-option=','--library-group=','--library-profile=')):continue
        result.append(value)
    if skip:raise ValueError('Missing source-build argument value')
    return result+['--app',str(args.app),'--build-dir',str(args.build_dir)]


def source_parallelism():
    if sys.platform=='darwin' and platform.machine().lower() in ('x86_64','amd64'):return '6'
    return str(max(1,min(4,os.cpu_count() or 1)))


def source_object_targets(build, name):
    """Bind Ninja objects and private caches bijectively to an owned source graph."""
    if name not in ('lckernel','lcunittest'):raise ValueError('Unknown source object target')
    build=build.resolve();target=source_targets(build)[name];groups=target.get('compileGroups',[])
    sources=set()
    for item in target.get('sources',[]):
        if 'compileGroupIndex' not in item:continue
        index=item['compileGroupIndex'];path=Path(item['path'])
        path=(path if path.is_absolute() else inventory.REPO_ROOT/path).resolve()
        if (type(index) is not int or not 0<=index<len(groups) or path in sources or
                not (path.is_relative_to(inventory.REPO_ROOT) or path.is_relative_to(build))):
            raise ValueError('Invalid/duplicate compiled kernel source')
        sources.add(path)
    directory=Path(target['paths']['build'])
    if not sources or directory.is_absolute() or '..' in directory.parts:
        raise ValueError('Missing/foreign kernel source graph')
    owner=build/directory/'CMakeFiles'/(name+'.dir');objects={}
    entries=read_json(build/'compile_commands.json')
    if not isinstance(entries,list):raise ValueError('Missing kernel compilation database')
    for item in entries:
        if not isinstance(item,dict) or not isinstance(item.get('file'),str):
            raise ValueError('Malformed kernel compilation database')
        source=Path(item['file']);source=(source if source.is_absolute() else build/source).resolve()
        raw=item.get('output','')
        if not isinstance(raw,str):raise ValueError('Malformed kernel object output')
        output=Path(raw);output=(output if output.is_absolute() else build/output).resolve()
        if source not in sources and not output.is_relative_to(owner):continue
        owned_output=(output in (owner/'cmake_pch.hxx.pch',owner/'cmake_pch.hxx.gch')
            if source==owner/'cmake_pch.hxx.cxx' else output.suffix=='.o')
        if (source not in sources or source in objects or Path(item.get('directory','')).resolve()!=build or
                not output.is_relative_to(owner) or not owned_output or output in objects.values() or
                '..' in Path(item.get('output','')).parts):
            raise ValueError('Foreign, escaping or duplicate kernel object mapping')
        objects[source]=output
    if objects.keys()!=sources:raise ValueError('Incomplete kernel source/object mapping')
    return sorted(path.relative_to(build).as_posix() for path in objects.values())


def kernel_object_targets(build):
    return source_object_targets(build,'lckernel')


def prebuild_cold_kernel(cmake,build,step,workers=None):
    # Intel hosted Mac cold builds can exceed one command's cap. Keep the
    # production target/link intact, but precompile bounded graph-owned chunks.
    # All commands still share the caller's unchanged total profile deadline.
    # The source/host entry point already rejects translated native tuples.
    if sys.platform!='darwin' or platform.machine().lower() not in ('x86_64','amd64'):return
    if not re.search(r'^CMAKE_GENERATOR:INTERNAL=Ninja$',(build/'CMakeCache.txt').read_text(),re.M):return
    workers=source_parallelism() if workers is None else workers
    objects=kernel_object_targets(build)
    for index in range(0,len(objects),32):
        step([str(cmake),'--build',str(build),'--config','Release','--target',*objects[index:index+32],
              '--parallel',workers],'kernel-part-'+str(index//32+1))


def source_targets(build):
    """Read the owned Release File API graph, never infer targets from filenames."""
    reply=build/'.cmake/api/v1/reply';indices=list(reply.glob('index-*.json'))
    if len(indices)!=1:raise ValueError('Missing/ambiguous source File API index')
    def document(ref):
        name=ref['jsonFile']
        if not isinstance(name,str) or Path(name).name!=name:raise ValueError('Escaping source File API reference')
        return read_json(reply/name)
    index=read_json(indices[0]);model=document(index['reply']['client-renderer-source']['codemodel-v2'])
    if (model['kind']!='codemodel' or model['version']['major']!=2 or
            Path(model['paths']['source']).resolve()!=inventory.REPO_ROOT or Path(model['paths']['build']).resolve()!=build.resolve()):
        raise ValueError('Foreign source File API model')
    configs=[c for c in model['configurations'] if c['name']=='Release']
    if len(configs)!=1:raise ValueError('Missing/ambiguous Release source configuration')
    targets={};identities=set()
    for ref in configs[0]['targets']:
        item=document(ref);name=item['name']
        identifier=item.get('id')
        if (name!=ref['name'] or not isinstance(identifier,str) or not identifier or
                identifier!=ref.get('id') or identifier in identities):
            raise ValueError('Duplicate/misbound source target')
        identities.add(identifier)
        # Visual Studio repeats predefined utilities per project; Ninja's Qt
        # autogen utilities must remain visible for the host object audit.
        if item.get('isGeneratorProvided'):
            predefined=name in ('ALL_BUILD','ZERO_CHECK','INSTALL','RUN_TESTS','PACKAGE')
            owner=re.sub(r'_autogen(?:_timestamp_deps)?$','',name)
            autogen=owner!=name and owner in {r['name'] for r in configs[0]['targets']}
            if (not (predefined or autogen) or item.get('type')!='UTILITY' or item.get('artifacts') or
                    item.get('compileGroups') or any('compileGroupIndex' in s for s in item.get('sources',[]))):
                raise ValueError('Unexpected generator-provided source target')
            if predefined:continue
        if name in targets or name in ('ALL_BUILD','ZERO_CHECK','INSTALL','RUN_TESTS','PACKAGE'):
            raise ValueError('Duplicate/misbound source target')
        targets[name]=item
    return targets


def host_object_batches(build,name):
    """Partition this UI object target's owned outputs into bounded Ninja builds."""
    if name not in ('lcui_objects','lcui_bindings_objects','lcui_widgets_objects'):
        raise ValueError('Unknown UI object target')
    target=source_targets(build).get(name,{})
    owner=Path('lcUI/CMakeFiles')/(name+'.dir')
    artifacts=target.get('artifacts',[])
    paths=[]
    for artifact in artifacts:
        path=Path(artifact.get('path',''))
        if (target.get('type')!='OBJECT_LIBRARY' or path.is_absolute() or '..' in path.parts or
                not path.is_relative_to(owner) or path.suffix not in ('.o','.obj','.pch','.gch') or
                not (build/path).resolve().is_relative_to(build.resolve())):
            raise ValueError('Foreign UI object build output: '+name)
        if path.suffix in ('.pch','.gch'):
            if path.name not in ('cmake_pch.hxx.pch','cmake_pch.hxx.gch'):
                raise ValueError('Foreign UI precompiled header: '+name)
        else:paths.append(path.as_posix())
    if not paths or len(paths)!=len(set(paths)):
        raise ValueError('Missing/duplicate UI object build outputs: '+name)
    paths=sorted(paths)
    return [paths[index:index+14] for index in range(0,len(paths),14)]


def project_cxx_standard():
    """The one C++ standard the top-level CMakeLists.txt builds the libraries at."""
    # This checkout's root, not inventory.REPO_ROOT, which fixtures may redirect.
    values=re.findall(r'^set\(CMAKE_CXX_STANDARD (\d+)\)$',(Path(__file__).resolve().parents[1]/'CMakeLists.txt').read_text(),re.M)
    if len(values)!=1:raise ValueError('Missing/ambiguous project C++ standard')
    return values[0]


# None: the project standard. Only the dedicated header-check consumers are
# held to C++14 (cpu_header_contract); the libraries build at the project's.
SOURCE_PRIVATE_PCH={
    'lckernel':(None,('<Eigen/Dense>',)),
    'lcviewernoqt':(None,('<Eigen/Dense>',)),
    'lcluascript':(None,('<Eigen/Dense>','<kaguya/kaguya.hpp>')),
    'lcunittest':('17',('<Eigen/Dense>','<gtest/gtest.h>'))}

TGA_TEST_SOURCE='unittest/luacmdinterface/tga_test.cpp'
TGA_TEST_IDS={'CliTgaTest.OutputTypeSelectionIsExplicitAndCaseInsensitive',
              'CliTgaTest.FramebufferMustCoverRequestedPixels',
              'CliTgaTest.OddWidthsHaveTightBottomLeftBgrRowsAndExplicitHeader',
              'CliTgaTest.DimensionsAndPayloadAreValidatedBeforeWriting',
              'CliTgaTest.DimensionsAreEncodedInLittleEndian',
              'CliTgaTest.ShortHeaderPayloadAndFlushFailuresPropagate'}

def require_tga_tests(discovered,origins=None):
    if not TGA_TEST_IDS<=set(discovered):raise ValueError('Required TGA tests missing')
    if origins is not None and any(origins.get(test,{}).get('path')!=TGA_TEST_SOURCE for test in TGA_TEST_IDS):
        raise ValueError('Required TGA test source origin mismatch')

CAIRO_TEST_SOURCE='unittest/lcviewernoqt/testcairofactory.cpp'
READBACK_TEST_IDS={'RenderReadbackTest.'+name for name in
    ('ReadbackOrdinary','ReadbackEmpty','ReadbackLimit','ReadbackOverflow','ReadbackStale','ReadbackWriteError')}
CAIRO_TEST_IDS={'ViewerFactoryTest.CairoOwnsCpuPixels',
                'ViewerFactoryTest.ImageEntityDrawsTranslatedTranslucentRowsRepeatedly',
                'RenderCairoTest.CairoCompatibilityOrdinary','RenderCairoTest.CairoCompatibilityEmpty',
                'RenderCairoTest.CairoCompatibilityLimit'}

def require_cairo_tests(discovered,origins):
    if not CAIRO_TEST_IDS<=set(discovered):raise ValueError('Required Cairo tests missing')
    if any(origins.get(test,{}).get('path')!=CAIRO_TEST_SOURCE for test in CAIRO_TEST_IDS):
        raise ValueError('Required Cairo test source origin mismatch')

GLEW_TEST_SOURCE='unittest/luacmdinterface/checkedglew_test.cpp'
GLEW_TEST_IDS={'CheckedGlewTest.RejectsPriorAndUnexpectedErrorsAndOnlyToleratesProbeEnum'}

def require_glew_tests(discovered,origins=None):
    if not GLEW_TEST_IDS<=set(discovered):raise ValueError('Required GLEW boundary tests missing')
    if origins is not None and any(origins.get(test,{}).get('path')!=GLEW_TEST_SOURCE for test in GLEW_TEST_IDS):
        raise ValueError('Required GLEW boundary test source origin mismatch')

LIFETIME_TEST_SOURCE='unittest/luacmdinterface/lifetime_test.cpp'
LIFETIME_TEST_IDS={'CliLifetimeTest.AcquiredResourcesReleaseOnceInReverseOrderOnExitAndException',
                   'CliLifetimeTest.CurlCallbackHandlesChunksOverflowAndExceptions'}

RHI_SCRIPT_TESTS={
    'ui/testscriptdock.cpp': {
        'RendererUiTest.SelectedSurfaceSubmitsWithoutLegacyContext',
        'ScriptDockTest.LuaCreatesLine','ScriptDockTest.LuaLinePreviewCancelCommitAndUndo'},
}
RHI_PYTHON_SCRIPT_TESTS={
    'ui/testscriptdock.cpp': {'ScriptDockTest.PythonCreatesLine',
        'ScriptDockTest.PythonRectanglePreviewCancelCommitAndUndo'},
    'ui/gui/testpyguibridge.cpp': {'PyGuiBridgeTest.PythonRectangleDragIsOneUndoStep',
        'PyGuiBridgeTest.PythonRectangleCreationIsOneUndoStep'},
}

def script_surface_tests(origins, python):
    """Require the real UI test sources before selecting an RHI scripting run."""
    groups=[RHI_SCRIPT_TESTS]+([RHI_PYTHON_SCRIPT_TESTS] if python else [])
    ids=[]
    for group in groups:
        for path,tests in group.items():
            for test in sorted(tests):
                if origins.get(test,{}).get('path')!='unittest/'+path:
                    raise ValueError('Missing or foreign RHI scripting test: '+test)
                ids.append(test)
    return sorted(ids)

def require_lifetime_tests(discovered,origins=None):
    if not LIFETIME_TEST_IDS<=set(discovered):raise ValueError('Required CLI lifetime tests missing')
    if origins is not None and any(origins.get(test,{}).get('path')!=LIFETIME_TEST_SOURCE for test in LIFETIME_TEST_IDS):
        raise ValueError('Required CLI lifetime test source origin mismatch')

def owns_tga_source(target):
    return owns_test_source(target,TGA_TEST_SOURCE)

def owns_test_source(target,expected):
    matches=[]
    for source in target.get('sources',[]):
        if not isinstance(source,dict) or not isinstance(source.get('path'),str):continue
        path=Path(source['path']);path=path if path.is_absolute() else inventory.REPO_ROOT/path
        if path.resolve()==(inventory.REPO_ROOT/expected).resolve():matches.append(source)
    if len(matches)!=1:return False
    index=matches[0].get('compileGroupIndex');groups=target.get('compileGroups',[])
    return (type(index) is int and isinstance(groups,list) and 0<=index<len(groups) and
            isinstance(groups[index],dict) and groups[index].get('language')=='CXX')


def source_check_graph(build):
    """Bind the one source-check build to its five explicit graph dependencies."""
    targets=source_targets(build);target=targets.get('lcrenderer_source_checks',{})
    required={name:targets.get(name,{}).get('id') for name in
        ('lcrenderertest','lcrenderer_headercheck','lcrenderer_api_headercheck','lcviewer_cpu_headercheck','lcunittest')}
    edges=target.get('dependencies',[]);ids=[edge.get('id') for edge in edges if isinstance(edge,dict)]
    if (target.get('type')!='UTILITY' or target.get('isGeneratorProvided',False) is not False or
            target.get('artifacts') or target.get('compileGroups') or
            any(not isinstance(s,dict) or 'compileGroupIndex' in s for s in target.get('sources',[])) or
            any(not isinstance(value,str) or not value for value in required.values()) or
            len(ids)!=len(edges) or any(not isinstance(value,str) or not value for value in ids) or
            len(ids)!=len(set(ids)) or not set(required.values())<=set(ids)):
        raise ValueError('Missing/changed source checks aggregate or required dependencies')
    private_pch=source_private_pch_graph(targets)
    if not owns_tga_source(targets['lcunittest']):
        raise ValueError('Required TGA test source missing')
    if not owns_test_source(targets['lcunittest'],GLEW_TEST_SOURCE):
        raise ValueError('Required GLEW boundary test source missing')
    if not owns_test_source(targets['lcunittest'],LIFETIME_TEST_SOURCE):
        raise ValueError('Required CLI lifetime test source missing')
    return dict(target=target['id'],required_targets=required,dependency_ids=sorted(ids),
                private_pch=private_pch)


def source_private_pch_graph(targets,tests=True):
    """Require the exact target-owned cache set; no consumer/header leakage."""
    expected={name:value for name,value in SOURCE_PRIVATE_PCH.items() if name!='lcunittest' or tests}
    # Intel UI source profiles opt into two additional private object caches.
    ui_names=('lcui_objects','lcui_widgets_objects')
    ui_cached=[name for name in ui_names if name in targets and
               any(g.get('precompileHeaders') for g in targets[name].get('compileGroups',[]))]
    if ui_cached and len(ui_cached)!=len(ui_names):raise ValueError('Incomplete private UI source PCH set')
    for name in ui_cached:
        expected[name]=(None,('<Eigen/Dense>','<memory>','<string>','<vector>'))
    private={}
    for name,(standard,headers) in expected.items():
        standard=standard or project_cxx_standard()
        item=targets.get(name,{});groups=item.get('compileGroups',[])
        kind='OBJECT_LIBRARY' if name in ('lcui_objects','lcui_widgets_objects') else 'EXECUTABLE' if name=='lcunittest' else 'SHARED_LIBRARY'
        if (item.get('type')!=kind or not groups or any(
                g.get('language')!='CXX' or g.get('languageStandard',{}).get('standard')!=standard or
                not isinstance(g.get('precompileHeaders'),list) or len(g['precompileHeaders'])!=len(headers) or
                any(not isinstance(h,dict) for h in g['precompileHeaders']) or
                [h.get('header') for h in g['precompileHeaders']]!=list(headers) for g in groups)):
            raise ValueError('Missing/changed private source PCH: '+name)
        private[name]=dict(target=item['id'],standard=standard,headers=list(headers),private=True)
    def linked_ui_cache(name,source):
        # CMake lists the object libraries' PCH outputs as noncompiled sources
        # of their shared-library/executable consumers.
        path=Path(source.get('path',''))
        path=(path if path.is_absolute() else inventory.REPO_ROOT/path).resolve()
        owned={((Path(s['path']) if Path(s['path']).is_absolute() else inventory.REPO_ROOT/s['path']).resolve().parent)
               for n in ui_cached for s in targets[n].get('sources',[])
               if Path(s.get('path','')).name in ('cmake_pch.hxx','cmake_pch.cxx','cmake_pch.hxx.cxx')}
        return (name in ('lcui','librecad') and 'compileGroupIndex' not in source and
                path.name in ('cmake_pch.hxx.pch','cmake_pch.hxx.gch') and
                path.parent in owned and path.parent.name in (n+'.dir' for n in ui_cached) and
                path.parent.parent.name=='CMakeFiles' and path.parent.parent.parent.name=='lcUI')
    if any(any(g.get('precompileHeaders') or any('cmake_pch' in f.get('fragment','')
            for f in g.get('compileCommandFragments',[])) for g in item.get('compileGroups',[])) or
            any(Path(s.get('path','')).name.startswith('cmake_pch') and not linked_ui_cache(name,s)
                for s in item.get('sources',[]))
            for name,item in targets.items() if name not in expected):
        raise ValueError('Private source PCH leaked into another target')
    return private


CPU_PUBLIC_HEADERS=('painters/lcpainter.h','painters/createpainter.h','painters/renderlimits.h',
    'painters/coverageboundary.h','painters/renderframe.h','painters/imagepixels.h','painters/rendersnapshot.h',
    'painters/pathtransform.h','painters/pathcommand.h','painters/pathrecordinglimits.h','painters/pathrecorder.h','painters/pathgeometry.h',
    'painters/pathpoint.h','painters/pathgradient.h','painters/readback.h','painters/textunicode.h','painters/glyphatlas.h',
    'painters/pathcoverage.h','painters/pathoutline.h',
    'painters/pathgeometry_curve.h','painters/pathcap.h','painters/pathdash.h','painters/pathstroke.h','painters/pathantialias.h','painters/pathfill.h','painters/pathhatch.h','painters/pathhatchtile.h',
    'painters/regiongeometry.h','painters/regiongradient.h','painters/regionhatch.h','painters/regionpainter.h','painters/pathframe.h','painters/recordingadapter.h','painters/rendererchoice.h','documentcanvas.h','lcdrawoptions.h')
CPU_HEADER_TEMPLATE='unittest/lcviewernoqt/cpu_headercheck.cpp.in'


def cpu_header_inputs():
    paths=[CPU_HEADER_TEMPLATE]+['lcviewernoqt/'+h for h in CPU_PUBLIC_HEADERS]
    return {p:sha256((inventory.REPO_ROOT/p).read_bytes()) for p in paths}


def cpu_header_contract(build,compiled=False):
    """Verify actual independent C++14 consumers, not a target name alone."""
    target=source_targets(build).get('lcviewer_cpu_headercheck',{})
    groups=target.get('compileGroups',[])
    if (target.get('type')!='OBJECT_LIBRARY' or not groups or
            any(g.get('language')!='CXX' or g.get('languageStandard',{}).get('standard')!='14' for g in groups)):
        raise ValueError('Missing independent C++14 CPU header target')
    template=(inventory.REPO_ROOT/CPU_HEADER_TEMPLATE).read_text()
    directory=build/'lcviewernoqt/cpu-headers';sources={}
    for header in CPU_PUBLIC_HEADERS:
        path=directory/(re.sub(r'[^A-Za-z0-9_]','_',header)+'.cpp')
        if path.read_text()!=template.replace('@LC_CPU_HEADER@',header):raise ValueError('Changed configured CPU header consumer')
        sources[str(path.resolve())]=sha256(path.read_bytes())
    actual=set()
    for source in target.get('sources',[]):
        if 'compileGroupIndex' not in source:continue
        if type(source['compileGroupIndex']) is not int or not 0<=source['compileGroupIndex']<len(groups):
            raise ValueError('Invalid CPU header compile group')
        path=Path(source['path']);name=str((path if path.is_absolute() else inventory.REPO_ROOT/path).resolve())
        if name in actual:raise ValueError('Duplicate CPU header source')
        actual.add(name)
    if actual!=sources.keys():raise ValueError('Missing/foreign independent CPU header source')
    outputs=inventory._bounded_bytes(directory/'objects-Release.txt',64*1024).decode().splitlines()
    if len(outputs)!=len(sources) or len(set(outputs))!=len(outputs):raise ValueError('Missing/duplicate CPU header object list')
    objects={};seen=set()
    for name in outputs:
        path=Path(name)
        if not path.is_absolute() or not path.resolve().is_relative_to(build.resolve()) or path.suffix not in ('.o','.obj'):
            raise ValueError('Foreign CPU header object')
        if path.resolve() in seen:raise ValueError('Duplicate resolved CPU header object')
        seen.add(path.resolve())
        if compiled:
            if not path.is_file() or path.stat().st_size==0:raise ValueError('CPU header object was not compiled')
            objects[str(path.resolve().relative_to(build.resolve()))]=sha256(path.read_bytes())
    return dict(standard='14',template_sha256=sha256((inventory.REPO_ROOT/CPU_HEADER_TEMPLATE).read_bytes()),
        headers_sha256={h:sha256((inventory.REPO_ROOT/'lcviewernoqt'/h).read_bytes()) for h in CPU_PUBLIC_HEADERS},
        configured_sources_sha256=sources,objects_sha256=objects)


PYTHON_TEST_SOURCES=('python/pythonbindings_test.cpp','python/demoscript_test.cpp','python/parity_test.cpp',
    'python/python_runtime_test.cpp','scripting/scriptcallback_test.cpp','scripting/scriptobject_test.cpp',
    'scripting/eventbus_test.cpp','scripting/customentitymanager_test.cpp')
LIBRARY_PROFILES={'cpu':(False,False,False),'legacy':(True,False,False),'dual':(True,True,False),
    'cpu-python':(False,False,True),'legacy-python':(True,False,True),
    'dual-python':(True,True,True),'rhi-python':(False,True,True)}
HOST_PROFILES=('legacy','dual','rhi','legacy-python','dual-python','rhi-python')

def host_uses_rhi(profile):
    return profile.removesuffix('-python') in ('dual','rhi')
# These source-owned backend tests still execute; only shared-ID parity excludes them.
LEGACY_TEST_IDS={'FontBookTest.CopyAssignmentPreservesDefaultLookup'}
UI_TEST_SOURCES=tuple('ui/'+name+'.cpp' for name in (
    'testtoolbar','testscriptdock','uitests','testlayers','testlinepatterns','testcommandline',
    'testcolorselect','testlinewidthselect','testmainwindow','testwindowmanager','gui/testmenuitem',
    'gui/testmenu','gui/testtoolbartab','gui/testtoolbargroup','gui/testtoolbarbutton',
    'gui/testinputguiwidgets','gui/testdialogwidget','gui/testpyguibridge'))


def library_profile_graph(build,flags,hosts=False):
    ui=hosts and flags['WITH_QT_UI'];cli=hosts and flags['WITH_LUACMDINTERFACE']
    if hosts and (not (ui or cli) or not (flags['WITH_LEGACY_OPENGL_RENDERER'] or flags['WITH_RHI_RENDERER']) or
                  (ui and not flags['WITH_PERSISTENCE'])):
        raise ValueError('Host checks require a real renderer host; UI also requires persistence')
    preflight=read_json(build/'renderer-preflight.json')
    if preflight.get('evidence_kind')!='renderer-option-preflight':raise ValueError('Missing effective renderer options')
    for key in ('WITH_RHI_RENDERER','WITH_LEGACY_OPENGL_RENDERER','WITH_QT_UI','WITH_LUACMDINTERFACE',
                'WITH_PYTHONSCRIPT','WITH_UNITTESTS','WITH_RENDERER_TESTS','WITH_RENDERING_UNITTESTS','WITH_CAIRO','WITH_PERSISTENCE'):
        if preflight['options'].get(key) is not flags[key]:raise ValueError('Effective source option mismatch: '+key)
    cache=(build/'CMakeCache.txt').read_text()
    for key,value in flags.items():
        if not re.search(r'^'+key+':BOOL='+('ON' if value else 'OFF')+r'$',cache,re.M):raise ValueError('Source cache option mismatch: '+key)
    targets=source_targets(build)
    expected={'lcviewer_opengl':flags['WITH_LEGACY_OPENGL_RENDERER'],'lcrenderer_rhi':flags['WITH_RHI_RENDERER'],
              'lcunittest':flags['WITH_UNITTESTS'],'lcluascript':True,'lcscripting':True,'lcviewernoqt':True,'lckernel':True,
              'lcviewer_cpu_headercheck':flags['WITH_UNITTESTS'],'lcbuildcontracttest':flags['WITH_UNITTESTS'],
              'librecad':ui,'lcui':ui and flags['WITH_UNITTESTS'],'lcui_objects':ui,'lcui_bindings_objects':ui,'lcui_widgets_objects':ui,
              'luacmdinterface':cli,'persistence':flags['WITH_PERSISTENCE'],'dxfrw':flags['WITH_PERSISTENCE'],
              'lcpythonscript':flags['WITH_PYTHONSCRIPT'],'lcuipy':False,
              'lcuipy_build_tree':flags['WITH_PYTHONSCRIPT'],
              'lcrenderertest':False,'lcrenderer_headercheck':False,'lcrenderer_api_headercheck':False}
    for key,present in expected.items():
        if (key in targets)!=present:raise ValueError('Library matrix target mismatch: '+key)
    if not re.search(r'^LC_RENDERER_SOURCE_PCH:BOOL=ON$',cache,re.M):
        raise ValueError('Cold source profile omits its explicit private PCH opt-in')
    private_pch=source_private_pch_graph(targets,tests=flags['WITH_UNITTESTS'])
    def sources(name):return [s['path'].replace('\\','/') for s in targets.get(name,{}).get('sources',[])]
    factory='painters/opengl/createpainter.cpp'
    if any(p.endswith(factory) for p in sources('lcviewernoqt')):raise ValueError('Legacy factory leaked into CPU target')
    if flags['WITH_LEGACY_OPENGL_RENDERER'] and not any(p.endswith(factory) for p in sources('lcviewer_opengl')):
        raise ValueError('Legacy library omits its real factory')
    for name in PYTHON_TEST_SOURCES:
        if any(p.endswith(name) for p in sources('lcunittest'))!=(flags['WITH_PYTHONSCRIPT'] and flags['WITH_UNITTESTS']):
            raise ValueError('Python test-source membership mismatch: '+name)
    if any(p.endswith('lcviewernoqt/fontbooktest.cpp') for p in sources('lcunittest'))!=(flags['WITH_LEGACY_OPENGL_RENDERER'] and flags['WITH_UNITTESTS']):
        raise ValueError('Legacy test-source membership mismatch: fontbooktest.cpp')
    if owns_tga_source(targets.get('lcunittest',{}))!=flags['WITH_UNITTESTS']:
        raise ValueError('TGA test-source membership mismatch')
    if owns_test_source(targets.get('lcunittest',{}),GLEW_TEST_SOURCE)!=flags['WITH_UNITTESTS']:
        raise ValueError('GLEW boundary test-source membership mismatch')
    if owns_test_source(targets.get('lcunittest',{}),LIFETIME_TEST_SOURCE)!=flags['WITH_UNITTESTS']:
        raise ValueError('CLI lifetime test-source membership mismatch')
    if any(p.endswith('scripting/luapersistence_test.cpp') for p in sources('lcunittest'))!=(flags['WITH_PYTHONSCRIPT'] and flags['WITH_PERSISTENCE'] and flags['WITH_UNITTESTS']):
        raise ValueError('Lua persistence test-source membership mismatch')
    if hosts:
        if owns_test_source(targets.get('lcunittest',{}),CAIRO_TEST_SOURCE)!=(flags['WITH_CAIRO'] and flags['WITH_UNITTESTS']):
            raise ValueError('Cairo test-source membership mismatch')
        test_sources={name:ui for name in UI_TEST_SOURCES}
        test_sources.update({'persistence/dxfexporttest.cpp':flags['WITH_PERSISTENCE'],
            'python/persistence_test.cpp':flags['WITH_PYTHONSCRIPT'] and flags['WITH_PERSISTENCE']})
        for name,enabled in test_sources.items():
            if any(p.endswith(name) for p in sources('lcunittest'))!=(enabled and flags['WITH_UNITTESTS']):
                raise ValueError('Host test-source membership mismatch: '+name)
    trace=inventory._bounded_bytes(build.parent/'trace.jsonl',64*1024*1024).splitlines()
    if not trace or inventory._json_bytes(trace[0]).get('version',{}).get('major')!=1:raise ValueError('Missing library configure trace')
    packages=[];cairo=False
    for line in trace[1:]:
        record=inventory._json_bytes(line)
        if record.get('cmd','').lower()=='find_package':packages.append(record['args'][0].lower())
        if record.get('cmd','').lower()=='pkg_check_modules' and record['args'][:2]==['CAIRO','REQUIRED']:
            cairo=any(a.startswith('cairo') for a in record['args'][2:])
    if not packages:raise ValueError('Empty library package-discovery trace')
    forbidden=set()
    forbidden.add('libdxfrw') # Persistence builds the vendored submodule in-tree; nothing is found.
    if not cli:forbidden.update(('glfw','glfw3','curl'))
    forbidden.update(p for p in packages if p.startswith('qt5'))
    if not flags['WITH_UNITTESTS']:forbidden.update(('gtest','gmock','googletest'))
    if not flags['WITH_PYTHONSCRIPT']:forbidden.update(p for p in packages if p.startswith('python'))
    elif 'python' not in packages:raise ValueError('Missing selected Python discovery')
    if not (flags['WITH_RHI_RENDERER'] or ui):forbidden.update(p for p in packages if p.startswith('qt6'))
    if not flags['WITH_LEGACY_OPENGL_RENDERER']:forbidden.update(('glew','glfw','glfw3','glm'))
    if not flags['WITH_RHI_RENDERER'] and not flags['WITH_LEGACY_OPENGL_RENDERER']:forbidden.add('opengl')
    if set(packages)&forbidden:raise ValueError('Forbidden library discovery: '+str(sorted(set(packages)&forbidden)))
    if hosts:
        required=({'qt6'} if ui or flags['WITH_RHI_RENDERER'] else set())|({'curl'} if cli else set())|({'glfw3'} if cli and flags['WITH_LEGACY_OPENGL_RENDERER'] else set())
        if not required<=set(packages) or cairo!=flags['WITH_CAIRO']:
            raise ValueError('Missing actual host dependency discovery')
    provider=None;path=build/'python-runtime-inventory.txt'
    if flags['WITH_PYTHONSCRIPT']:
        raw=inventory._bounded_bytes(path,64*1024);provider={}
        for line in raw.decode().splitlines():
            key,separator,value=line.partition('=')
            if not separator or key in provider:raise ValueError('Malformed Python provider inventory')
            provider[key]=value
        if provider.get('provider_implementation')!='CPython':raise ValueError('Missing CPython provider identity')
        version=re.fullmatch(r'([0-9]+)\.([0-9]+)\.[0-9]+',provider.get('provider_version',''))
        # Windows CPython 3.12 has no SOABI variable, but EXT_SUFFIX identifies
        # its exact interpreter/architecture ABI. Preserve the empty SOABI.
        windows_abi=(sys.platform=='win32' and version and provider.get('provider_soabi')=='' and
            provider.get('provider_platform')=='win-amd64' and
            provider.get('provider_extension_suffix')=='.cp'+version[1]+version[2]+'-win_amd64.pyd')
        if provider.get('provider_pointer_bits')!='64' or not provider.get('provider_version') or not (provider.get('provider_soabi') or windows_abi):
            raise ValueError('Missing Python provider ABI')
        for key in ('executable','link_library'):
            selected=Path(provider[key])
            if not selected.is_absolute() or not selected.is_file():raise ValueError('Missing Python provider file: '+key)
            provider[key+'_sha256']=sha256(selected.read_bytes())
        provider['headers_sha256']={str(Path(p)/'Python.h'):sha256((Path(p)/'Python.h').read_bytes()) for p in provider['include_dirs'].split(';')}
        provider['inventory_sha256']=sha256(raw)
    elif path.exists():raise ValueError('Python OFF produced a runtime inventory')
    host_sdk={}
    if hosts:
        def entry(name):
            values=re.findall(r'^'+name+r':[^=\n]+=([^\n]+)$',cache,re.M)
            if len(values)!=1 or not Path(values[0]).is_absolute():raise ValueError('Missing host SDK cache identity: '+name)
            return Path(values[0]).resolve(strict=True)
        # libdxfrw is the vendored third_party submodule (the dxfrw target above);
        # an external SDK in the cache would be ignored, so it is refused.
        if re.search(r'^(?:LIBDXFRW_INCLUDE_DIR|LIBDXFRW_LIBRARY|libdxfrw_DIR):',cache,re.M):
            raise ValueError('External libdxfrw SDK in a vendored-libdxfrw build')
        modules=(['Qt6Core','Qt6Gui'] if ui or flags['WITH_RHI_RENDERER'] else [])+(
            ['Qt6Widgets','Qt6UiTools','Qt6Svg'] if ui else [])+(
            ['Qt6OpenGL','Qt6OpenGLWidgets'] if ui and flags['WITH_LEGACY_OPENGL_RENDERER'] else [])+(
            ['Qt6ShaderTools'] if flags['WITH_RHI_RENDERER'] else [])
        for name in modules:
            selected=entry(name+'_DIR')/(name+'Config.cmake')
            host_sdk[str(selected)]=sha256(selected.read_bytes())
    return dict(targets=sorted(targets),package_discoveries=packages,python_provider=provider,
                host_sdk_files_sha256=host_sdk,private_pch=private_pch,
                cpu_headers=cpu_header_contract(build) if flags['WITH_UNITTESTS'] else None,
                legacy_factory_owner='lcviewer_opengl' if flags['WITH_LEGACY_OPENGL_RENDERER'] else None)


def library_artifacts(build,names,types=('STATIC_LIBRARY','SHARED_LIBRARY')):
    """Hash actual owned library outputs named by the Release File API graph."""
    targets=source_targets(build);result={};seen=set()
    for name in names:
        target=targets[name];outputs=target.get('artifacts',[])
        if target.get('type') not in types or not outputs:
            raise ValueError('Missing production library artifacts: '+name)
        result[name]={};required=False
        for item in outputs:
            path=Path(item['path']);path=(path if path.is_absolute() else build/path).resolve()
            if not path.is_relative_to(build.resolve()) or path in seen:
                raise ValueError('Foreign/duplicate/uncompiled production library artifact: '+name)
            seen.add(path)
            required=required or path.suffix.lower()!='.pdb'
            # MSVC advertises a PDB even for Release configurations without
            # debug-information flags. Actual DLL/import/object outputs remain
            # mandatory, and any emitted PDB is fingerprinted too.
            if sys.platform=='win32' and path.suffix.lower()=='.pdb' and not path.exists():continue
            if not path.is_file() or path.stat().st_size==0:
                raise ValueError('Foreign/duplicate/uncompiled production library artifact: '+name)
            result[name][str(path.relative_to(build.resolve()))]=sha256(path.read_bytes())
        if not result[name] or not required:raise ValueError('Missing production library artifacts: '+name)
    return result


def build_library_matrix(args,selected,sdk,parent,tests=True,inputs=None):
    inputs=production_inputs() if inputs is None else inputs
    profiles=dict(LIBRARY_PROFILES)
    if not tests:profiles['rhi']=(False,True,False)
    group=getattr(args,'library_group','all')
    if group not in ('all','core','python'):raise ValueError('Unknown source library group')
    selected_profile=getattr(args,'library_profile',None)
    if selected_profile is not None and (group!='python' or selected_profile not in profiles or
            not profiles[selected_profile][2]):
        raise ValueError('Library profile selection requires one Python-enabled profile')
    overrides={p:{} for p in profiles}
    for value in args.case_cmake_option:
        profile,separator,option=value.partition(':')
        if not separator or profile not in profiles:raise ValueError('Unknown source library SDK profile')
        data=build_sdk_options([option]);key=next(iter(data))
        if key in overrides[profile]:raise ValueError('Duplicate source library SDK option')
        overrides[profile].update(data)
    records=[];common_ids={};python_provider=None
    env={k:v for k,v in os.environ.items() if not k.startswith('GTEST_') and k not in ('DISPLAY','XAUTHORITY','WAYLAND_DISPLAY','WAYLAND_SOCKET')}
    for profile,(legacy,rhi,python) in profiles.items():
        # Python test profiles retain a fresh CPU baseline for exact ID parity.
        # CI requires both groups; the default standalone matrix remains whole.
        if group!='all' and python!=(group=='python') and not (tests and profile=='cpu'):continue
        if selected_profile is not None and profile not in (selected_profile,'cpu'):continue
        print('R1 library '+profile+': starting (group '+group+', tests '+('ON' if tests else 'OFF')+')',flush=True)
        directory=parent/'library-matrix'/profile;build=directory/'build'
        query=build/'.cmake/api/v1/query/client-renderer-source';query.mkdir(parents=True);(query/'codemodel-v2').touch()
        flags=dict(selected['configuration']['expected_options'],WITH_LEGACY_OPENGL_RENDERER=legacy,WITH_RHI_RENDERER=rhi,WITH_PYTHONSCRIPT=python,
            WITH_UNITTESTS=tests,WITH_RENDERER_TESTS=False,WITH_PERSISTENCE=False,WITH_LIBOPENCAD=False,WITH_DOCUMENTATION=False,
            WITH_COVERAGE=False,TINYSPLINE_BUILD_EXAMPLES=False)
        deadline=time.monotonic()+1200;commands=[]
        # Stable metadata for this immutable profile avoids rebuilding/relinking
        # the kernel just because a later staged command has a newer clock.
        profile_env=dict(env,SOURCE_DATE_EPOCH=str(int(time.time())))
        def step(command,name):
            where=directory/name;where.mkdir();remaining=deadline-time.monotonic()
            if remaining<=0:raise ValueError('Library build deadline expired; logs in '+str(directory))
            commands.append(run_command(command,where,min(args.timeout,remaining),profile_env))
        command=[str(Path(args.cmake or shutil.which('cmake')).resolve(strict=True)),'-S',str(inventory.REPO_ROOT),'-B',str(build),
            '-DCMAKE_BUILD_TYPE=Release','-DCMAKE_CONFIGURATION_TYPES=Release','-DCMAKE_INSTALL_PREFIX='+str(directory/'stage'),
            '-DLC_RENDERER_SOURCE_PCH:BOOL=ON',
            '--trace-expand','--trace-format=json-v1','--trace-redirect='+str(directory/'trace.jsonl')]
        if args.generator:command+=['-G',args.generator]
        selected_sdk=dict(sdk,**overrides[profile])
        command+=['-D'+k+'='+v for k,v in selected_sdk.items()]
        command+=['-D'+k+':BOOL='+('ON' if v else 'OFF') for k,v in flags.items()]
        forbidden=['libdxfrw','Qt5']+(['Qt6'] if not rhi else [])+(['GLEW','glew','glfw3','glm'] if not legacy else [])
        if not tests:forbidden+=['GTest','GMock','googletest']
        if not python:forbidden+=['Python','Python3','PythonInterp','PythonLibs']
        if not rhi and not legacy:forbidden+=['OpenGL']
        command+=['-DCMAKE_DISABLE_FIND_PACKAGE_'+p+'=ON' for p in forbidden]
        step(command,'configure');observed=library_profile_graph(build,flags)
        if python and 'Python_EXECUTABLE' in selected_sdk and Path(selected_sdk['Python_EXECUTABLE']).resolve()!=Path(observed['python_provider']['executable']).resolve():
            raise ValueError('Configured Python differs from requested SDK')
        prebuild_cold_kernel(command[0],build,step)
        targets=['lckernel','lcviewernoqt','lcscripting','lcluascript']+(['lcpythonscript'] if python else [])
        targets+=(['lcviewer_opengl'] if legacy else [])+(['lcrenderer_rhi'] if rhi else [])
        if tests:targets+=['lcunittest','lcviewer_cpu_headercheck']
        for target in targets:
            step([command[0],'--build',str(build),'--config','Release','--target',target,'--parallel',source_parallelism()],'compile-'+target)
        if not tests:
            artifacts=library_artifacts(build,targets)
            if library_profile_graph(build,flags)!=observed:raise ValueError('Production build evidence changed')
            if python:
                if python_provider not in (None,observed['python_provider']):raise ValueError('Python profiles selected different providers')
                python_provider=observed['python_provider']
            record=dict(schema_version=1,evidence_kind='r1-library-compile-only',phase_or_platform_accepted=False,
                runtime_tests_executed=False,profile=profile,library_group=group,options=flags,observed=observed,commands=commands,
                artifacts_sha256=artifacts,source_sha256=inputs,profile_budget_seconds=1200,command_timeout_seconds=args.timeout)
            (directory/'library-build.json').write_text(json.dumps(record,indent=2)+'\n');records.append(record)
            continue
        app=build/'bin'/('lcunittest'+('.exe' if sys.platform=='win32' else ''));binary=sha256(app.read_bytes())
        step([str(app),'--gtest_list_tests'],'cpu-discovery')
        listing=re.sub(br'^LibreCAD v[^\r\n]+\r?\n',b'',(directory/'cpu-discovery/stdout.log').read_bytes(),count=1)
        found=gtest_discovery(listing);require_tga_tests(found);require_glew_tests(found);require_lifetime_tests(found);xml=directory/'cpu-tests/tests.xml'
        step([str(app),'--gtest_output=xml:'+str(xml)],'cpu-tests');gtest_results(xml.read_bytes(),found)
        backend_ids=LEGACY_TEST_IDS if legacy else set()
        if (set(found)&LEGACY_TEST_IDS)!=backend_ids:raise ValueError('Library profile omitted or leaked legacy tests')
        shared_ids=sorted(set(found)-backend_ids)
        if python in common_ids and common_ids[python]!=shared_ids:raise ValueError('Library profiles compiled out different CPU/Python IDs')
        common_ids[python]=shared_ids
        python_ids=sorted(set(shared_ids)-set(common_ids[False])) if python else []
        if python:
            if not set(common_ids[False])<set(shared_ids):raise ValueError('Python build lost CPU IDs or omitted Python tests')
            if not {'PythonRuntime.IsolatedProviderIgnoresAmbientPaths','PythonRuntime.RuntimeConfigurationIsValidatedInFreshProcesses'}<=set(python_ids):
                raise ValueError('Python build omitted selected-provider runtime probes')
            if python_provider not in (None,observed['python_provider']):raise ValueError('Python profiles selected different providers')
            python_provider=observed['python_provider']
        if sha256(app.read_bytes())!=binary or library_profile_graph(build,flags)!=observed:raise ValueError('Library build evidence changed')
        record=dict(schema_version=1,evidence_kind='r1-library-option-build',phase_or_platform_accepted=False,
            profile=profile,library_group=group,options=flags,observed=observed,commands=commands,cpu_ids=found,
            base_cpu_ids=common_ids[False],backend_ids=sorted(backend_ids),python_ids=python_ids,app_sha256=binary,cpu_headers=cpu_header_contract(build,True),
            source_sha256=inputs,profile_budget_seconds=1200,command_timeout_seconds=args.timeout)
        (directory/'library-build.json').write_text(json.dumps(record,indent=2)+'\n');records.append(record)
    if inputs!=production_inputs():raise ValueError('Library matrix source/helper changed during execution')
    return records


def build_library_tests(args):
    """Run one native Python profile and its CPU parity baseline, without RHI builds."""
    if (args.platform!=native_platform() or args.library_group!='python' or args.library_profile not in
            ('cpu-python','legacy-python','dual-python','rhi-python') or args.app or args.build_dir or
            getattr(args,'provider_prefix',None) or getattr(args,'configuration',None) or getattr(args,'backend',None) or
            getattr(args,'device',None) or getattr(args,'mode',None) or getattr(args,'expected_qpa',None) or
            getattr(args,'expected_revision',None) or getattr(args,'expected_arch',None) or
            getattr(args,'expected_dpr',None) is not None or getattr(args,'expect_failure',None) or
            getattr(args,'scenario','standard')!='standard' or getattr(args,'background','opaque')!='opaque' or
            getattr(args,'xvfb_run',None) or getattr(args,'weston',None) or getattr(args,'weston_prefix',None) or
            getattr(args,'weston_input_tool',None) or getattr(args,'icd_manifest',[]) or
            getattr(args,'vulkan_validation_manifest',None) or getattr(args,'vulkan_validation_library',None)):
        raise ValueError('Library tests require one native Python profile and fresh CPU/profile builds only')
    configuration='cpu-source/'+args.platform+'/cpu/cpu/none/none'
    selected=inventory.select_case_requirements(inventory.validate_case_manifest(),'R1',configuration)
    if selected['configuration']['platform']!=native_platform() or selected['configuration']['expected_options']['WITH_UNITTESTS'] is not True:
        raise ValueError('Python library tests require the native tests-ON CPU baseline')
    sdk=build_sdk_options(args.cmake_option);helpers=helper_digests();headers=cpu_header_inputs();inputs=production_inputs()
    cmake=Path(args.cmake or shutil.which('cmake') or '').resolve(strict=True)
    args.report_dir.mkdir(parents=True,exist_ok=True)
    directory=Path(tempfile.mkdtemp(prefix='library-tests-',dir=args.report_dir)).resolve()
    records=build_library_matrix(args,selected,sdk,directory,inputs=inputs)
    if (helper_digests()!=helpers or cpu_header_inputs()!=headers or production_inputs()!=inputs):
        raise ValueError('Library tests source/helper/header changed during execution')
    record=dict(schema_version=1,evidence_kind='r1-python-library-tests',phase_or_platform_accepted=False,
        runtime_tests_executed=True,configuration=configuration,library_group='python',library_profile=args.library_profile,
        profiles=records,source_sha256=inputs,cpu_header_sources_sha256=headers,**helpers,
        cmake=str(cmake),cmake_sha256=sha256(cmake.read_bytes()),profile_budget_seconds=1200,
        command_timeout_seconds=args.timeout)
    (directory/'library-tests.json').write_text(json.dumps(record,indent=2)+'\n')
    print('R1 Python library tests: PASS (CPU baseline + '+args.library_profile+'); '+str(directory),flush=True)
    return directory


CAIRO_IMAGE_FIXTURE = 'unittest/lcviewernoqt/fixtures/image-5x5.png'


def production_inputs(hosts=False):
    paths=subprocess.check_output(['git','ls-files','--cached','--others','--exclude-standard','-z'],
        cwd=inventory.REPO_ROOT).decode().split('\0')
    result = {p:sha256((inventory.REPO_ROOT/p).read_bytes()) for p in sorted(set(paths)) if p and
        (p == CAIRO_IMAGE_FIXTURE or (hosts and p == 'scripts/tests/fixtures/cli-resource-text.lua') or
         p == 'lcviewernoqt/painters/opengl/resources/fonts/ABeeZee-Regular.otf' or
         Path(p).suffix in ('.c','.cpp','.h','.hpp','.in','.cmake','.vert','.frag') or Path(p).name in ('CMakeLists.txt','conanfile.py')
         or (hosts and p.startswith(('lcUI/','res/','lcUIPy/'))))
        and (inventory.REPO_ROOT/p).is_file()}
    if CAIRO_IMAGE_FIXTURE not in result:raise ValueError('Missing Cairo image fixture')
    return result


def host_object_graph(build,flags):
    """Audit actual File API objects, independent of Make/Ninja/MSVC syntax."""
    targets=source_targets(build);object_names=('lcui_bindings_objects','lcui_objects','lcui_widgets_objects');compiled=[];outputs=[]
    if not flags['WITH_QT_UI'] and any(n in targets for n in (*object_names,'lcui','librecad')):
        raise ValueError('CLI-only host graph contains UI targets')
    if flags['WITH_QT_UI']:
        for name in object_names:
            objects=targets.get(name,{})
            groups=objects.get('compileGroups',[])
            if objects.get('type')!='OBJECT_LIBRARY' or not groups or any(
                g.get('language')!='CXX' or int(g.get('languageStandard',{}).get('standard','0'))<17 or
                (any(d['define'].split('=')[0]=='LC_WITH_PYTHONSCRIPT' for d in g.get('defines',[]))
                 !=flags['WITH_PYTHONSCRIPT']) for g in groups):
                raise ValueError('Missing UI object C++17/Python compile requirements: '+name)
            if flags['WITH_PYTHONSCRIPT'] and targets['lcuipy_build_tree']['id'] not in {
                d['id'] for d in objects.get('dependencies',[])}:
                raise ValueError('UI compilation lacks Python module-generation dependency: '+name)
            units=[s for s in objects.get('sources',[]) if 'compileGroupIndex' in s]
            artifacts=[(build/a['path']).resolve() for a in objects.get('artifacts',[])]
            if not units or len(units)!=len(artifacts):raise ValueError('Missing compiled UI objects: '+name)
            # CMake represents a private PCH as a generated compilation and
            # artifact. It participates in the graph but is not a UI source.
            pch=(build/'lcUI/CMakeFiles'/(name+'.dir')/'cmake_pch.hxx.cxx').resolve()
            def source_path(s):
                path=Path(s['path'])
                return (path if path.is_absolute() else inventory.REPO_ROOT/path).resolve()
            real_units=[s for s in units if source_path(s)!=pch]
            for artifact in artifacts:
                if artifact.suffix in ('.pch','.gch') and artifact not in (
                        pch.with_suffix('.pch'),pch.with_suffix('.gch'),
                        pch.parent/'cmake_pch.hxx.pch',pch.parent/'cmake_pch.hxx.gch'):
                    raise ValueError('Foreign UI precompiled header: '+name)
            artifacts=[p for p in artifacts if p.suffix not in ('.pch','.gch')]
            if name=='lcui_bindings_objects':
                expected={'lcUI/lua/guibridge.cpp','lcUI/managers/copymanager.cpp'}
                if flags['WITH_PYTHONSCRIPT']:expected.add('lcUI/python/pyguibridge.cpp')
                actual={(Path(s['path']) if Path(s['path']).is_absolute() else inventory.REPO_ROOT/s['path']).resolve() for s in units}
                if actual!={(inventory.REPO_ROOT/p).resolve() for p in expected} or name+'_autogen' in targets:
                    raise ValueError('Binding objects omit, duplicate or generate UI code')
            if name=='lcui_widgets_objects':
                widget_root=(inventory.REPO_ROOT/'lcUI/widgets').resolve()
                actual=[source_path(s) for s in real_units]
                if (not all(p.is_relative_to(widget_root) and p.suffix=='.cpp' for p in actual) or
                        targets['lcui_objects']['id'] not in {d['id'] for d in objects.get('dependencies',[])} or name+'_autogen' in targets):
                    raise ValueError('Widget objects have foreign sources, missing UIC ownership dependency or redundant generation')
            compiled+=real_units;outputs+=artifacts
        names=[Path(s['path']).name for s in compiled]
        inputs=[(Path(s['path']) if Path(s['path']).is_absolute() else inventory.REPO_ROOT/s['path']).resolve() for s in compiled]
        if (len(outputs)!=len(compiled) or len(set(outputs))!=len(outputs) or
                len(set(inputs))!=len(inputs) or any(not (p.is_relative_to(inventory.REPO_ROOT) or p.is_relative_to(build.resolve())) for p in inputs) or
                any(not p.is_relative_to(build.resolve()) for p in outputs) or
                sum(n in ('mocs_compilation.cpp','mocs_compilation_Release.cpp') for n in names)!=1 or names.count('qrc_resource.cpp')!=1):
            raise ValueError('Missing, duplicated or foreign compiled UI/Qt objects')
    hosts=(['librecad']+(['lcui'] if flags['WITH_UNITTESTS'] else []) if flags['WITH_QT_UI'] else [])+(
        ['luacmdinterface'] if flags['WITH_LUACMDINTERFACE'] else [])
    for name in hosts:
        target=targets.get(name,{})
        if target.get('type')!=('SHARED_LIBRARY' if name=='lcui' else 'EXECUTABLE'):
            raise ValueError('Wrong host artifact type: '+name)
        deps={d['id'] for d in target.get('dependencies',[])}
        if ((flags['WITH_LEGACY_OPENGL_RENDERER'] and targets['lcviewer_opengl']['id'] not in deps) or
                (not flags['WITH_LEGACY_OPENGL_RENDERER'] and any(d.startswith('lcviewer_opengl::') for d in deps)) or
                (flags['WITH_RHI_RENDERER'] and targets['lcrenderer_rhi']['id'] not in deps)):
            raise ValueError('Host is missing a selected renderer dependency')
        if name=='luacmdinterface':continue
        # File API source paths are relative to the top-level source tree,
        # including generated objects when CI builds inside the checkout.
        actual=[(inventory.REPO_ROOT/s['path'].replace('$(Configuration)','Release')).resolve()
            for s in target.get('sources',[]) if Path(s['path']).suffix.lower() in ('.o','.obj')]
        if (not {targets[n]['id'] for n in object_names}<=deps or len(actual)!=len(outputs) or set(actual)!=set(outputs) or
                any('compileGroupIndex' in s for s in target.get('sources',[])) or name+'_autogen' in targets):
            raise ValueError('Host recompiles or omits shared UI objects: '+name)
    standard=project_cxx_standard()
    for name in ('lckernel','lcviewernoqt'):
        groups=[g for g in targets[name].get('compileGroups',[]) if g['language']=='CXX']
        if not groups or any(g.get('languageStandard',{}).get('standard')!=standard for g in groups):
            raise ValueError('UI requirements changed the CPU targets\' C++ standard')
    return dict(ui_compilations=len(compiled),shared_object_paths=sorted(str(p.relative_to(build.resolve())) for p in outputs))


def host_test_selection(raw,discovered,inputs):
    """Bind every compiled list-only GTest ID to its owned source/header origin.

    Native discovery handles conditional/typed/parameterized registrations; it is
    never execution proof. Text and JSON discovery must describe the same IDs.
    """
    if len(raw)>8*1024*1024:raise ValueError('Oversized compiled GTest discovery metadata')
    data=inventory._json_bytes(raw);origins={};widget=[];required=[];lines={}
    if not isinstance(data,dict):raise ValueError('Malformed compiled GTest discovery metadata')
    suites=data.get('testsuites')
    if type(data.get('tests')) is not int or not isinstance(suites,list) or not suites:
        raise ValueError('Missing compiled GTest source-origin metadata')
    for suite in suites:
        if not isinstance(suite,dict):raise ValueError('Malformed compiled GTest suite metadata')
        name=suite.get('name');cases=suite.get('testsuite')
        if not isinstance(name,str) or not name or not isinstance(cases,list) or type(suite.get('tests')) is not int or suite['tests']!=len(cases):
            raise ValueError('Malformed compiled GTest suite metadata')
        for case in cases:
            if not isinstance(case,dict):raise ValueError('Malformed compiled GTest case metadata')
            test=case.get('name');file=case.get('file');line=case.get('line')
            if not isinstance(test,str) or not test or not isinstance(file,str) or '\0' in file or type(line) is not int or line<=0:
                raise ValueError('Missing compiled GTest source origin')
            ident=name+'.'+test;path=Path(file);path=(path if path.is_absolute() else inventory.REPO_ROOT/path).resolve()
            if (ident in origins or not path.is_relative_to(inventory.REPO_ROOT/'unittest') or not path.is_file() or
                    path.suffix not in ('.c','.cc','.cpp','.cxx','.h','.hpp')):
                raise ValueError('Duplicate or foreign compiled GTest source origin')
            relative=path.relative_to(inventory.REPO_ROOT).as_posix()
            if relative not in inputs:raise ValueError('Unbound compiled GTest source: '+relative)
            if relative not in lines:
                content=path.read_bytes()
                if inputs[relative]!=sha256(content):raise ValueError('Unbound or changed compiled GTest source: '+relative)
                lines[relative]=len(content.splitlines())
            if line>lines[relative]:
                raise ValueError('Unbound or changed compiled GTest source: '+relative)
            origins[ident]=dict(path=relative,line=line)
            (widget if relative.startswith('unittest/ui/') else required).append(ident)
    if data['tests']!=len(origins) or set(origins)!=set(discovered) or not required:
        raise ValueError('Text/JSON GTest discovery differs or omits non-widget tests')
    return dict(required_ids=sorted(required),widget_ids=sorted(widget),origins=origins)


def installed_host_files(build,prefix,original_prefix,names,windows=False):
    """Bind an owned install tree to CMake's manifest and actual target paths.

    This is a system-SDK install check, not a standalone runtime/package claim.
    The original manifest survives the subsequent prefix move unchanged.
    """
    prefix=prefix.resolve(strict=True);original_prefix=original_prefix.resolve()
    raw=(build/'install_manifest.txt').read_bytes();files={}
    for line in raw.decode().splitlines():
        path=Path(line)
        if not path.is_absolute() or not path.is_relative_to(original_prefix):
            raise ValueError('Foreign host install manifest path')
        relative=path.relative_to(original_prefix)
        target=prefix/relative
        if ('..' in relative.parts or (relative.as_posix() in files and not windows) or not target.is_file() or
                not target.resolve().is_relative_to(prefix)):
            raise ValueError('Missing, duplicate or escaping host install file')
        files[relative.as_posix()]=sha256(target.read_bytes())
    actual={p.relative_to(prefix).as_posix() for p in prefix.rglob('*') if p.is_file() or p.is_symlink()}
    if not files or set(files)!=actual:
        raise ValueError('Host install tree differs from its manifest; missing='+str(sorted(set(files)-actual))+
            '; extra='+str(sorted(actual-set(files))))
    targets=source_targets(build);installed={}
    for name in names:
        target=targets[name];destinations={d['path'] for d in target.get('install',{}).get('destinations',[])}
        artifacts=target.get('artifacts',[])
        if windows:
            # MSVC exposes the import archive and DLL in the same target. Only
            # the runtime output belongs beside the installed executable.
            suffix='.exe' if target.get('type')=='EXECUTABLE' or name in ('luacmdinterface','librecad') else '.dll'
            artifacts=[a for a in artifacts if Path(a['path']).suffix.lower()==suffix]
            if len(artifacts)!=1:raise ValueError('Missing or ambiguous Windows runtime artifact: '+name)
            if any(Path(d).is_absolute() or '..' in Path(d).parts for d in destinations):
                raise ValueError('Non-relative host target installation: '+name)
            # GNUInstallDirs may receive a normal variable from Conan rather
            # than a cache entry. Bind the actual File API destinations to the
            # complete manifest, requiring exactly one installed runtime.
            destinations={d for d in destinations if (Path(d)/Path(artifacts[0]['path']).name).as_posix() in files}
        if len(destinations)!=1 or len(artifacts)!=1:
            raise ValueError('Missing or ambiguous host target installation: '+name)
        # File API reports both ARCHIVE and LIBRARY destinations for a shared
        # target even when they name the same directory on Unix.
        destination=Path(next(iter(destinations)))
        if destination.is_absolute() or '..' in destination.parts:
            raise ValueError('Non-relative host target installation: '+name)
        relative=(destination/Path(artifacts[0]['path']).name).as_posix()
        if relative not in files or relative in installed.values():
            raise ValueError('Missing or duplicate installed host target: '+name)
        installed[name]=relative
    return dict(manifest_sha256=sha256(raw),files_sha256=files,targets=installed)


def installed_host_loads(raw,prefix,installed,macos,windows=False):
    """Require each project dependency to load from the relocated install tree."""
    text=raw.decode(errors='replace')
    paths=(text.splitlines() if windows else re.findall(r'^dyld\[\d+\]: (?:<[-0-9A-Fa-f]+> )?(/[^\r\n]+)$',text,re.MULTILINE) if macos else
           re.findall(r'calling init:\s+(/[^\r\n]+)',text))
    expected={Path(p).name:str((prefix/p).resolve()) for name,p in installed.items() if name not in ('luacmdinterface','librecad')}
    loaded={}
    for value in paths:
        path=Path(value.strip())
        if path.name not in expected:continue
        if path.resolve()!=Path(expected[path.name]) or not path.is_file() or not path.resolve().is_relative_to(prefix):
            raise ValueError('Host loaded a project library outside its relocated prefix')
        loaded[path.name]=str(path.resolve())
    if set(loaded)!=set(expected):raise ValueError('Missing relocated host project-library load evidence')
    return dict(libraries=loaded,loader_log_sha256=sha256(raw))


def source_production_build(build, flags):
    """Bind an embedded identity to the current source and selected host options."""
    validate_production_build(build)
    root=inventory.REPO_ROOT
    revision=subprocess.check_output(['git','rev-parse','HEAD'],cwd=root,text=True).strip()
    dirty=bool(subprocess.check_output(['git','status','--porcelain','--untracked-files=normal'],cwd=root))
    cmake=(root/'lcrenderer/rhi/CMakeLists.txt').read_text()
    paths=re.search(r'set\(_rhi_inputs\s+([^)]*)\)',cmake).group(1).split()
    manifest=''.join(sha256((root/p).read_bytes())+'  '+p+'\n' for p in sorted(paths))
    if (build['revision']!=revision or build['gitDirty']!=dirty or
            build['inputHash']!=sha256(manifest.encode()) or
            any(build['options'].get(k)!=v for k,v in flags.items() if k in build['options'])):
        raise ValueError('Renderer production build differs from source or host options')
    return build


def installed_renderer_check(args, widget):
    """Run an installed launcher and bind its observed output to supplied artifact bytes."""
    if args.platform!=native_platform() or args.device not in ('hardware','software'):
        raise ValueError('Installed widget checks require a native platform and explicit device')
    if (not args.expected_revision or not re.fullmatch(r'[0-9a-f]{40}',args.expected_revision) or
            args.expected_qpa not in INSTALLED_QPAS.get(args.platform, ()) or
            not args.app or not args.package_artifact or args.build_source or args.xvfb_run or
            args.build_dir or args.configuration or args.library_matrix or args.r4_canvas or args.r4_cli or args.r4_legacy or args.r3_text or
            args.backend or args.mode or args.cmake_option or args.generator or args.case_cmake_option):
        raise ValueError('Installed widget checks require a package, launcher, revision and real QPA')
    # Preserve the launcher name for symlink-based dispatch such as snap.
    app=args.app.absolute();artifact=args.package_artifact.resolve(strict=True)
    before=(installed_file_digest(app.resolve(strict=True)),installed_file_digest(artifact))
    args.report_dir.mkdir(parents=True,exist_ok=True)
    kind='widget' if widget else 'cli'
    directory=Path(tempfile.mkdtemp(prefix='installed-'+kind+'-',dir=args.report_dir)).resolve()
    report=directory/(kind+'.json');image=directory/('widget.png' if widget else 'cli.tga');command_dir=directory/'process'
    command_dir.mkdir()
    env={k:v for k,v in os.environ.items() if not k.startswith(
        ('QT_','QML','PYTHON','LD_','DYLD_','GTEST_','LC_RENDERER_','LC_TEST_'))}
    env.update(QT_QPA_PLATFORM=args.expected_qpa,LIBRECAD_SETTINGS_DIR=str(directory/'settings'),
               LIBRECAD_REQUIRE_BUNDLED_PYTHON='1',LIBRECAD_REQUIRE_FULL_ELF_CLOSURE='1',
               PYTHONHOME='/__librecad_python_poison__',PYTHONPATH='/__librecad_python_poison__')
    api='metal' if args.platform.startswith('MAC-') else 'vulkan'
    command=[str(app),*args.app_argument,'--renderer='+api]
    if widget:
        command+=['--render-smoke=widget','--renderer-report='+str(report),'--render-output='+str(image)]
    else:
        fixture=directory/'cli-resource-text.lua'
        fixture.write_bytes((inventory.REPO_ROOT/'scripts/tests/fixtures/cli-resource-text.lua').read_bytes())
        command+=['--renderer-report',str(report),'-i',fixture.as_uri(),'-w','321','-h','239','-o',str(image)]
    run_command(command,command_dir,args.timeout,env,preserve_argv0=True)
    evidence=installed_render_evidence(directory,widget,args.platform,args.device,args.expected_qpa,args.expected_revision)
    if before!=(installed_file_digest(app.resolve(strict=True)),installed_file_digest(artifact)):
        raise ValueError('Installed launcher or artifact changed during execution')
    record=dict(schema=1,kind='installed-'+kind+'-check',phase_or_platform_accepted=False,
        platform=args.platform,revision=args.expected_revision,expected_device=args.device,qpa=args.expected_qpa,
        launcher=str(app),launcher_sha256=before[0],artifact=str(artifact),artifact_sha256=before[1],
        evidence=evidence,process_sha256=sha256((command_dir/'processes.json').read_bytes()))
    (directory/('installed-'+kind+'.json')).write_text(json.dumps(record,indent=2)+'\n',encoding='utf-8')
    print('Installed '+kind+' check: PASS (source and output only); '+str(directory),flush=True)
    return directory


def installed_widget_check(args):
    return installed_renderer_check(args, True)


def build_host_source(args):
    """Fresh real UI/CLI host build using installed SDKs, never a GUI-less alias."""
    if args.platform!=native_platform():raise ValueError('Host builds require the matching native platform')
    if args.app or args.build_dir or args.configuration or args.case_cmake_option or getattr(args,'_worker_directory',None):
        raise ValueError('Host checks require one fresh owned profile, not reused/graphics build inputs')
    if args.host_kind not in ('both','ui','cli') or (args.host_no_persistence and args.host_kind!='cli'):
        raise ValueError('Persistence OFF requires an explicit CLI-only host profile')
    install=getattr(args,'host_install',False)
    if install and (args.host_kind=='both' or not host_uses_rhi(args.host_profile) and args.host_kind=='ui'):
        raise ValueError('Host install requires a CLI-only or RHI UI-only profile')
    if getattr(args,'host_bundle',False) and (not install or args.host_kind!='ui' or sys.platform!='darwin'):
        raise ValueError('Bundle qualification requires an installed native Mac UI host')
    ui=args.host_kind!='cli';cli=args.host_kind!='ui'
    sdk=build_sdk_options(args.cmake_option);helpers=helper_digests();inputs=production_inputs(hosts=True)
    tests=args.host_tests=='ON';python=args.host_profile.endswith('-python')
    flags=dict(WITH_QT_UI=ui,WITH_LUACMDINTERFACE=cli,WITH_PERSISTENCE=not args.host_no_persistence,
        WITH_CAIRO=args.host_cairo,WITH_LEGACY_OPENGL_RENDERER=not args.host_profile.startswith('rhi'),WITH_RHI_RENDERER=host_uses_rhi(args.host_profile),
        WITH_PYTHONSCRIPT=python,WITH_UNITTESTS=tests,WITH_RENDERER_TESTS=False,WITH_RENDERING_UNITTESTS=False,
        WITH_LIBOPENCAD=False,WITH_DOCUMENTATION=False,WITH_COVERAGE=False,TINYSPLINE_BUILD_EXAMPLES=False)
    args.report_dir.mkdir(parents=True,exist_ok=True)
    directory=Path(tempfile.mkdtemp(prefix='host-',dir=args.report_dir)).resolve();build=directory/'build'
    query=build/'.cmake/api/v1/query/client-renderer-source';query.mkdir(parents=True);(query/'codemodel-v2').touch()
    cmake=str(Path(args.cmake or shutil.which('cmake')).resolve(strict=True))
    deadline=time.monotonic()+1200;commands=[]
    env={k:v for k,v in os.environ.items() if not k.startswith('GTEST_') and k not in
         ('DISPLAY','XAUTHORITY','WAYLAND_DISPLAY','WAYLAND_SOCKET','PYTHONHOME','PYTHONPATH','DESTDIR',
          'LC_RENDERER_DLL_REPORT','LC_TEST_RENDERER')}
    env.update(QT_QPA_PLATFORM='offscreen',LIBRECAD_SETTINGS_DIR=str(directory/'settings'),
               SOURCE_DATE_EPOCH=str(int(time.time())))
    def step(command,label,expected=0,environment=None):
        where=directory/label;where.mkdir();remaining=deadline-time.monotonic()
        if remaining<=0:raise ValueError('Host profile deadline expired; logs in '+str(directory))
        commands.append(run_command(command,where,min(args.timeout,remaining),env if environment is None else environment,expected_exit=expected))
        return where
    command=[cmake,'-S',str(inventory.REPO_ROOT),'-B',str(build),'-DCMAKE_BUILD_TYPE=Release',
        '-DCMAKE_CONFIGURATION_TYPES=Release','-DCMAKE_INSTALL_PREFIX='+str(directory/'stage'),
        '-DLC_RENDERER_SOURCE_PCH:BOOL=ON',
        '--trace-expand','--trace-format=json-v1','--trace-redirect='+str(directory/'trace.jsonl')]
    if args.generator:command+=['-G',args.generator]
    command+=['-D'+k+'='+v for k,v in sdk.items()]+['-D'+k+':BOOL='+('ON' if v else 'OFF') for k,v in flags.items()]
    forbidden=['Qt5','Qt5Core','Qt5Gui','Qt5Widgets']
    if not (ui or flags['WITH_RHI_RENDERER']):forbidden+=['Qt6']
    if not cli:forbidden+=['glfw','glfw3','CURL']
    forbidden+=['libdxfrw'] # Vendored in-tree for persistence builds, never discovered.
    if not tests:forbidden+=['GTest','GMock','googletest']
    if not python:forbidden+=['Python','Python3','PythonInterp','PythonLibs']
    command+=['-DCMAKE_DISABLE_FIND_PACKAGE_'+p+'=ON' for p in forbidden]
    step(command,'configure');observed=library_profile_graph(build,flags,hosts=True);objects=host_object_graph(build,flags)
    if python and 'Python_EXECUTABLE' in sdk and Path(sdk['Python_EXECUTABLE']).resolve()!=Path(observed['python_provider']['executable']).resolve():
        raise ValueError('Host selected a different Python SDK')
    # More workers shorten the cold Intel kernel chunks and final host links;
    # command and profile deadlines remain unchanged.
    host_workers='16' if args.platform=='MAC-X64' else source_parallelism()
    prebuild_cold_kernel(cmake,build,step,host_workers)
    libraries=['lckernel','lcviewernoqt','lcscripting']
    if flags['WITH_LEGACY_OPENGL_RENDERER']:libraries.insert(2,'lcviewer_opengl')
    if flags['WITH_PERSISTENCE']:libraries+=['persistence']
    libraries+=['lcluascript'] # Its persistence dependency has its own command cap.
    if python:libraries+=['lcpythonscript']
    if flags['WITH_RHI_RENDERER']:libraries+=['lcrenderer_rhi']
    # Stage actual dependency targets explicitly; each command keeps its cap and
    # the entire profile shares the same 1,200-second deadline, including tests.
    host_names=(['librecad']+(['lcui'] if tests else []) if ui else [])+(['luacmdinterface'] if cli else [])
    test_names=['lcunittest','lcviewer_cpu_headercheck'] if tests else []
    overlap_tests=ui and tests and args.platform == 'MAC-ARM64'
    early_cli=ui and cli and args.platform=='MAC-X64'
    host_targets=[name for name in host_names if not (early_cli and name=='luacmdinterface')]
    test_targets=test_names if not overlap_tests else []
    # Each independent library retains the command cap; combined cold Python
    # and Lua compilation must not exhaust it before either target finishes.
    # All stages still share the original total profile deadline.
    if args.platform=='MAC-X64':
        # Let Ninja schedule independent cold libraries together; serial target
        # invocations can consume the full host-profile budget on Intel runners.
        batches=(('base',('lckernel','lcviewernoqt')),
                 ('renderers',('lcviewer_opengl','lcscripting','lcrenderer_rhi')+
                              (('lcviewer_cpu_headercheck',) if tests else ())))
        for label,batch in batches:
            targets=[name for name in batch if name in libraries or (tests and name=='lcviewer_cpu_headercheck')]
            if targets:
                step([cmake,'--build',str(build),'--config','Release','--target',*targets,
                      '--parallel','20'],'library-'+label)
        if 'persistence' in libraries:
            step([cmake,'--build',str(build),'--config','Release','--target','persistence',
                  '--parallel','20'],'library-persistence')
        for name in ('lcluascript','lcpythonscript'):
            if name in libraries:
                targets=[name]+(['luacmdinterface'] if name==('lcpythonscript' if python else 'lcluascript') and early_cli else [])
                step([cmake,'--build',str(build),'--config','Release','--target',*targets,
                      '--parallel','20'],'library-'+name)
    else:
        for name in libraries:
            step([cmake,'--build',str(build),'--config','Release','--target',name,'--parallel',host_workers],'library-'+name)
    # Share the ARM Mac graph. On Intel, overlap test objects with UI objects
    # in bounded commands to preserve the total profile budget.
    stages=(('ui-bindings',['lcui_bindings_objects'] if ui else []),
            ('ui-objects',['lcui_objects'] if ui else []),
            ('ui-widgets',(['lcui_widgets_objects'] if ui else [])+(test_names if overlap_tests else [])),
            ('hosts',host_targets),('tests',test_targets))
    if args.platform=='MAC-X64' and ui:
        # Widget and binding objects can compile alongside the shared UI objects
        # once UIC has run. Balance owned Ninja outputs across the same commands.
        ui_outputs=[p for name in ('lcui_objects','lcui_widgets_objects','lcui_bindings_objects')
                 for batch in host_object_batches(build,name) for p in batch]
        if tests:ui_outputs+=source_object_targets(build,'lcunittest')
        # Round-robin across targets to distribute expensive translation units.
        # Limit each invocation independently while retaining the shared deadline.
        count=(len(ui_outputs)+15)//16
        for index in range(count):
            step([cmake,'--build',str(build),'--config','Release','--target',*ui_outputs[index::count],
                  '--parallel','24'],'ui-objects-'+str(index+1))
        stages=stages[3:]
    for label,names in stages:
        if names:
            if overlap_tests and label=='ui-widgets':workers='6'
            elif args.platform=='MAC-X64' and label=='tests':workers='20'
            else:workers=host_workers
            step([cmake,'--build',str(build),'--config','Release','--target',*names,'--parallel',workers],label)
    if install:
        # This C archive is installed by TinySpline but is not a CLI link
        # dependency. Build it before freezing binaries/testing; a later ALL
        # build would regenerate kernel build timestamps and relink consumers.
        step([cmake,'--build',str(build),'--config','Release','--target','tinyspline','--parallel',host_workers],
            'install-prerequisites')
    artifacts=library_artifacts(build,libraries+(['lcui_bindings_objects','lcui_objects','lcui_widgets_objects'] if ui else [])+host_names+(['lcunittest'] if tests else []),
        types=('STATIC_LIBRARY','SHARED_LIBRARY','OBJECT_LIBRARY','EXECUTABLE'))
    app=lambda name:build/'bin'/(name+('.exe' if sys.platform=='win32' else ''))
    widget_smoke=None
    if getattr(args,'host_widget_smoke',False):
        if not ui or not flags['WITH_RHI_RENDERER']:
            raise ValueError('Widget smoke requires an RHI UI host')
        api='metal' if args.platform.startswith('MAC-') else 'vulkan'
        report=directory/'widget-smoke.json';png=directory/'widget-smoke.png'
        command=[str(app('librecad')),'--renderer='+api,'--render-smoke=widget',
                 '--renderer-report='+str(report),'--render-output='+str(png)]
        smoke_env=dict(env,QT_QPA_PLATFORM='cocoa' if api=='metal' else
                       'windows' if sys.platform=='win32' else 'xcb')
        if sys.platform.startswith('linux'):
            xvfb=shutil.which('xvfb-run')
            if not xvfb:raise ValueError('Widget smoke requires xvfb-run')
            command=[xvfb,'-a',*command]
        step(command,'widget-smoke',environment=smoke_env)
        widget_smoke=validate_widget_smoke(report,png,args.platform)
        widget_smoke['build']=source_production_build(read_json(report)['build'],flags)
    legacy_smoke=None
    if getattr(args,'host_legacy_smoke',False):
        if args.host_kind!='ui' or not tests or not flags['WITH_RHI_RENDERER']:
            raise ValueError('Legacy host smoke requires a tested dual UI profile')
        family='macos' if args.platform.startswith('MAC-') else 'windows' if args.platform=='WIN-X64' else 'linux'
        qpa={'macos':'cocoa','windows':'windows','linux':'xcb'}[family]
        smoke_args=argparse.Namespace(configuration='legacy-'+family+'/'+args.platform+'/dual-legacy/widget/'+qpa+'/any',
            backend='legacy-opengl',device='any',mode='widget',expected_qpa=qpa,build_source=False,
            r4_cli=False,r4_canvas=False,expect_failure=None,weston=None,xvfb_run=True,timeout=args.timeout)
        legacy_smoke=run_legacy_contracts(smoke_args,dict(build=build,directory=directory,step=step,env=env,flags=flags))
    cli_smoke=None
    if getattr(args,'host_cli_smoke',False):
        if not cli or not flags['WITH_RHI_RENDERER']:
            raise ValueError('CLI smoke requires an RHI CLI host')
        api='metal' if args.platform.startswith('MAC-') else 'vulkan'
        output=directory/'cli-smoke.tga'
        report=directory/'cli-smoke.json'
        fixture=(inventory.REPO_ROOT/'scripts/tests/fixtures/cli-resource-text.lua').resolve()
        command=[str(app('luacmdinterface')),'--renderer='+api,'--renderer-report',str(report),'-i',fixture.as_uri(),
                 '-w','321','-h','239','-o',str(output)]
        smoke_env=dict(env,QT_QPA_PLATFORM='cocoa' if api=='metal' else
                       'windows' if sys.platform=='win32' else 'xcb')
        if sys.platform.startswith('linux'):
            xvfb=shutil.which('xvfb-run')
            if not xvfb:raise ValueError('CLI smoke requires xvfb-run')
            command=[xvfb,'-a',*command]
        step(command,'cli-smoke',environment=smoke_env)
        cli_smoke=validate_cli_smoke(output)
        data=read_json(report)
        device=validate_production_device(data.get('device'),args.platform)
        if (data.get('schema')!=1 or data.get('kind')!='cli-smoke' or
                (data.get('width'),data.get('height'))!=(321,239) or device.get('api')!=api or
                device.get('device')!=('virtual' if api=='metal' else 'software') or
                not device.get('name') or not re.fullmatch(r'[0-9a-f]{64}',device.get('shaderHash',''))):
            raise ValueError('Invalid CLI renderer evidence')
        cli_smoke['build']=source_production_build(data.get('build'),flags)
    if cli:
        where=step([str(app('luacmdinterface')),'--help'],'cli-help',1)
        help_text=(where/'stdout.log').read_bytes()
        if b'Allowed options' not in help_text or b'default out.tga' not in help_text:
            raise ValueError('Missing real CLI help or TGA default')
        missing=directory/'inferred-unsupported.png'
        explicit=directory/'explicit-unsupported.tga';explicit.write_bytes(b'unchanged')
        for label,path,options in (('cli-reject-inferred',missing,[]),
                                   ('cli-reject-explicit',explicit,['-t','png'])):
            where=step([str(app('luacmdinterface')),'-i','file:nonexistent.lua','-o',str(path),*options],label,1)
            if b'Unsupported output format: only TGA is supported' not in (where/'stderr.log').read_bytes():
                raise ValueError('Missing CLI unsupported-format diagnostic')
        if missing.exists() or explicit.read_bytes()!=b'unchanged':
            raise ValueError('Unsupported CLI format changed output')
    discovered=[];selection=dict(required_ids=[],widget_ids=[],origins={});script_ids=[]
    if tests:
        where=step([str(app('lcunittest')),'--gtest_list_tests',
            '--gtest_output=json:'+str(directory/'discovery/compiled-tests.json')],'discovery')
        listing=without_application_banner((where/'stdout.log').read_bytes())
        discovered=gtest_discovery(listing)
        selection=host_test_selection(inventory._bounded_bytes(where/'compiled-tests.json',8*1024*1024),discovered,inputs)
        require_tga_tests(discovered,selection['origins'])
        if flags['WITH_CAIRO']:require_cairo_tests(discovered,selection['origins'])

        require_glew_tests(discovered,selection['origins'])
        require_lifetime_tests(discovered,selection['origins'])
        if not ui and selection['widget_ids']:raise ValueError('CLI-only build contains widget test registrations')
        test_filter=':'.join(selection['required_ids'])
        listing=step([str(app('lcunittest')),'--gtest_list_tests','--gtest_filter='+test_filter],'selected-discovery')
        filtered=without_application_banner((listing/'stdout.log').read_bytes())
        selected_ids(filtered,selection['required_ids'])
        where=step([str(app('lcunittest')),'--gtest_filter='+test_filter,
            '--gtest_output=xml:'+str(directory/'non-widget-tests/tests.xml')],'non-widget-tests')
        selected_results(filtered,(where/'tests.xml').read_bytes(),selection['required_ids'])
        if flags['WITH_RHI_RENDERER']:
            if ui:
                ids=script_ids=script_surface_tests(selection['origins'],python)
                test_filter=':'.join(ids)
                listing=step([str(app('lcunittest')),'--gtest_list_tests','--gtest_filter='+test_filter],
                             'script-surface-discovery')
                filtered=without_application_banner((listing/'stdout.log').read_bytes())
                selected_ids(filtered,ids)
                api='metal' if args.platform.startswith('MAC-') else 'vulkan'
                qpa='cocoa' if api=='metal' else 'windows' if sys.platform=='win32' else 'xcb'
                script_env=dict(env,LC_TEST_RENDERER=api,QT_QPA_PLATFORM=qpa)
                command=[str(app('lcunittest')),'--gtest_filter='+test_filter,
                         '--gtest_output=xml:'+str(directory/'script-surface/tests.xml')]
                if sys.platform.startswith('linux'):
                    xvfb=shutil.which('xvfb-run')
                    if not xvfb:raise ValueError('RHI scripting tests require xvfb-run')
                    command=[xvfb,'-a',*command]
                where=step(command,'script-surface',environment=script_env)
                selected_results(filtered,(where/'tests.xml').read_bytes(),ids)
            platform_id=args.platform
            host='macos' if platform_id.startswith('MAC-') else 'windows' if platform_id=='WIN-X64' else 'linux'
            qpa='cocoa' if host=='macos' else 'windows' if host=='windows' else 'xcb'
            config='source-'+host+'/'+platform_id+'/rhi-only/offscreen/'+qpa+'/hardware'
            # Readback CPU contracts run in the host's GTest binary without a device.
            cases=inventory.select_case_requirements(inventory.validate_case_manifest(),'R4',config)
            cases=dict(cases,requirements=[row for row in cases['requirements'] if row['dataset']=='readback'])
            ids=[row['test'] for row in cases['requirements']]
            if set(ids)!=READBACK_TEST_IDS:raise ValueError('Readback manifest IDs differ from required tests')
            for name in ids:
                if selection['origins'].get(name,{}).get('path') not in (
                    'unittest/lcviewernoqt/testrenderframe.cpp','unittest/luacmdinterface/tga_test.cpp'):
                    raise ValueError('Readback contract source missing or foreign: '+name)
            test_filter=':'.join(ids)
            listing=step([str(app('lcunittest')),'--gtest_list_tests','--gtest_filter='+test_filter],'readback-discovery')
            filtered=without_application_banner((listing/'stdout.log').read_bytes())
            selected_ids(filtered,ids)
            where=step([str(app('lcunittest')),'--gtest_filter='+test_filter,
                '--gtest_output=xml:'+str(directory/'readback-contracts/tests.xml')],'readback-contracts')
            executed=selected_results(filtered,(where/'tests.xml').read_bytes(),ids)
            case_observations(cases,executed,'r4')

        if flags['WITH_CAIRO'] and args.platform == 'LINUX-X64':
            cases=inventory.select_case_requirements(inventory.validate_case_manifest(),'R4',
                'cairo/LINUX-X64/cairo/cpu/none/none')
            ids=[row['test'] for row in cases['requirements']]
            if any(selection['origins'].get(name,{}).get('path') != CAIRO_TEST_SOURCE for name in ids):
                raise ValueError('Cairo contract source missing or foreign')
            test_filter=':'.join(ids)
            listing=step([str(app('lcunittest')),'--gtest_list_tests','--gtest_filter='+test_filter],'cairo-discovery')
            filtered=without_application_banner((listing/'stdout.log').read_bytes())
            selected_ids(filtered,ids)
            where=step([str(app('lcunittest')),'--gtest_filter='+test_filter,
                '--gtest_output=xml:'+str(directory/'cairo-contracts/tests.xml')],'cairo-contracts')
            executed=selected_results(filtered,(where/'tests.xml').read_bytes(),ids)
            case_observations(cases,executed,'r4')
        cpu_header_contract(build,True)
    installation=None
    if install:
        stage=directory/'stage';relocated=directory/'relocated-prefix'
        step([cmake,'--install',str(build),'--config','Release','--prefix',str(stage)],'install')
        host='librecad' if ui else 'luacmdinterface'
        names=[n for n in libraries if n!='lcrenderer_rhi']+[host]
        windows=sys.platform=='win32'
        installation=installed_host_files(build,stage,stage,names,windows)
        stage.rename(relocated)
        if installed_host_files(build,relocated,stage,names,windows)!=installation:
            raise ValueError('Host install changed during relocation')
        clean={k:v for k,v in env.items() if not k.startswith(('LD_','DYLD_'))}
        if windows:clean['LC_RENDERER_DLL_REPORT']=str(directory/('installed-widget' if ui else 'installed-cli-help')/'modules.txt')
        else:clean['DYLD_PRINT_LIBRARIES' if sys.platform=='darwin' else 'LD_DEBUG']='1' if sys.platform=='darwin' else 'libs'
        if ui:
            api='metal' if args.platform.startswith('MAC-') else 'vulkan'
            report=directory/'installed-widget.json';png=directory/'installed-widget.png'
            command=[str(relocated/installation['targets'][host]),'--renderer='+api,'--render-smoke=widget',
                     '--renderer-report='+str(report),'--render-output='+str(png)]
            clean['QT_QPA_PLATFORM']='cocoa' if api=='metal' else 'windows' if windows else 'xcb'
            if sys.platform.startswith('linux'):
                xvfb=shutil.which('xvfb-run')
                if not xvfb:raise ValueError('Installed UI smoke requires xvfb-run')
                command=[xvfb,'-a',*command]
            where=step(command,'installed-widget',environment=clean)
            installation['render']=validate_widget_smoke(report,png,args.platform)
            installation['render']['build']=source_production_build(read_json(report)['build'],flags)
        else:
            where=step([str(relocated/installation['targets'][host]),'--help'],'installed-cli-help',1,clean)
            if b'Allowed options' not in (where/'stdout.log').read_bytes():raise ValueError('Missing installed CLI help')
        raw=inventory._bounded_bytes(where/('modules.txt' if windows else 'stderr.log'),8*1024*1024)
        installation['loads']=installed_host_loads(raw,relocated,installation['targets'],sys.platform=='darwin',windows)
        if ui:
            smoke_env={k:v for k,v in clean.items() if k not in ('LD_DEBUG','DYLD_PRINT_LIBRARIES','LC_RENDERER_DLL_REPORT')}
            command=[str(relocated/installation['targets'][host]),'--python-smoke']
            if sys.platform.startswith('linux'):
                command=[shutil.which('xvfb-run'),'-a',*command]
            where=step(command,'installed-python',0 if python else 2,smoke_env)
            output=(where/'stdout.log').read_bytes();errors=(where/'stderr.log').read_bytes()
            if python and b'Python runtime smoke passed:' not in output:
                raise ValueError('Missing installed Python runtime smoke evidence')
            if not python and b'Python runtime smoke is unavailable' not in errors:
                raise ValueError('Missing disabled Python diagnostic')
            installation['python']=dict(enabled=python,stdout_sha256=sha256(output),stderr_sha256=sha256(errors))
        if flags['WITH_RHI_RENDERER'] and not ui:
            api='metal' if args.platform.startswith('MAC-') else 'vulkan'
            output=directory/'installed-render.tga';report=directory/'installed-render.json'
            fixture=(inventory.REPO_ROOT/'scripts/tests/fixtures/cli-resource-text.lua').resolve()
            command=[str(relocated/installation['targets']['luacmdinterface']),'--renderer='+api,
                '--renderer-report',str(report),'-i',fixture.as_uri(),'-w','321','-h','239','-o',str(output)]
            clean={k:v for k,v in clean.items() if k not in ('LD_DEBUG','DYLD_PRINT_LIBRARIES','LC_RENDERER_DLL_REPORT')}
            clean['QT_QPA_PLATFORM']='cocoa' if api=='metal' else 'windows' if windows else 'xcb'
            if sys.platform.startswith('linux'):
                xvfb=shutil.which('xvfb-run')
                if not xvfb:raise ValueError('Installed CLI smoke requires xvfb-run')
                command=[xvfb,'-a',*command]
            step(command,'installed-cli-render',environment=clean)
            data=read_json(report)
            if data.get('schema')!=1 or data.get('kind')!='cli-smoke':raise ValueError('Invalid installed CLI report')
            validate_production_device(data.get('device'),args.platform)
            installation['render']=dict(output=validate_cli_smoke(output),build=source_production_build(data.get('build'),flags))
        if getattr(args,'host_bundle',False):
            if sys.platform!='darwin' or not ui or not flags['WITH_RHI_RENDERER']:
                raise ValueError('Bundle qualification requires a native RHI UI host')
            bundle=directory/'LibreCAD.app'
            bundle_env={k:v for k,v in clean.items() if not k.startswith(('DYLD_','LD_'))}
            bundle_env.update(LIBRECAD_BUNDLE_PYTHON='ON' if python else 'OFF',PYTHON_EXECUTABLE=sys.executable)
            if os.environ.get('QT_ROOT_DIR'):
                qt_bin=Path(os.environ['QT_ROOT_DIR'])/'bin'
                bundle_env.update(MACDEPLOYQT=str(qt_bin/'macdeployqt'),QTPATHS=str(qt_bin/'qtpaths'))
            step([str(inventory.REPO_ROOT/'scripts/macos-install/createBundle.sh'),str(relocated),str(bundle)],
                 'bundle-create',environment=bundle_env)
            step(['/usr/bin/codesign','--verify','--deep','--strict',str(bundle)],'bundle-signature')
            archive=directory/'LibreCAD.zip'
            step(['/usr/bin/ditto','-c','-k','--keepParent',str(bundle),str(archive)],'bundle-archive')
            unpacked=directory/'unpacked'
            step(['/usr/bin/ditto','-x','-k',str(archive),str(unpacked)],'bundle-extract')
            app=unpacked/'LibreCAD.app'
            step(['/usr/bin/codesign','--verify','--deep','--strict',str(app)],'bundle-extracted-signature')
            api='metal'
            report=directory/'bundle-widget.json';png=directory/'bundle-widget.png'
            smoke_env={k:v for k,v in clean.items() if not k.startswith(('DYLD_','QT_','PYTHON'))}
            smoke_env.update(QT_QPA_PLATFORM='cocoa',LIBRECAD_REQUIRE_BUNDLED_PYTHON='1',
                             PYTHONHOME='/__librecad_python_poison__',PYTHONPATH='/__librecad_python_poison__')
            launcher=app/'Contents/MacOS/librecad'
            step([str(launcher),'--renderer='+api,'--render-smoke=widget',
                  '--renderer-report='+str(report),'--render-output='+str(png)],'bundle-widget',environment=smoke_env)
            data=read_json(report)
            device=data['device']['device']
            if device not in ('hardware','virtual'):
                raise ValueError('Unexpected bundle Metal device')
            validate_production_device(data['device'],args.platform,device)
            evidence=validate_widget_smoke(report,png,args.platform,device)
            if data.get('qpa')!='cocoa' or any(data.get(k) is not True for k in ('exposed','submitted','recreated')):
                raise ValueError('Missing bundle presentation evidence')
            source_production_build(data['build'],flags)
            where=step([str(launcher),'--python-smoke'],'bundle-python',0 if python else 2,smoke_env)
            output=(where/'stdout.log').read_bytes();errors=(where/'stderr.log').read_bytes()
            if (python and b'Python runtime smoke passed:' not in output) or (
                    not python and b'Python runtime smoke is unavailable' not in errors):
                raise ValueError('Missing bundle Python smoke evidence')
            installation['bundle_candidate']=dict(archive_sha256=installed_file_digest(archive),
                launcher_sha256=installed_file_digest(launcher.resolve()),render=evidence,
                python_enabled=python,accepted=False)
        if getattr(args,'host_appimage',False):
            if args.platform!='LINUX-X64' or not ui or not flags['WITH_RHI_RENDERER']:
                raise ValueError('AppImage qualification requires a native Linux x64 RHI UI host')
            package=directory/'appimage'
            step([str(inventory.REPO_ROOT/'scripts/ubuntu-install/createRendererAppImage.sh'),
                  str(relocated),str(package),subprocess.check_output(
                      ['git','rev-parse','HEAD'],cwd=inventory.REPO_ROOT,text=True).strip()], 'appimage-create')
            images=list(package.glob('*.AppImage'))
            if len(images)!=1:raise ValueError('Expected one renderer AppImage')
            image=images[0]
            report=directory/'appimage-widget.json';png=directory/'appimage-widget.png'
            smoke_env={k:v for k,v in clean.items() if not k.startswith(('LD_','QT_','PYTHON'))}
            smoke_env.update(QT_QPA_PLATFORM='xcb',APPIMAGE_EXTRACT_AND_RUN='1',
                LIBRECAD_REQUIRE_BUNDLED_PYTHON='1',PYTHONHOME='/__librecad_python_poison__',
                PYTHONPATH='/__librecad_python_poison__',VK_DRIVER_FILES=os.environ['VK_DRIVER_FILES'])
            xvfb=shutil.which('xvfb-run')
            if not xvfb:raise ValueError('AppImage qualification requires xvfb-run')
            step([xvfb,'-a',str(image),'--renderer=vulkan','--render-smoke=widget',
                  '--renderer-report='+str(report),'--render-output='+str(png)],'appimage-widget',environment=smoke_env)
            evidence=validate_widget_smoke(report,png,args.platform,'software')
            data=read_json(report)
            if data.get('qpa')!='xcb' or any(data.get(k) is not True for k in ('exposed','submitted','recreated')):
                raise ValueError('Missing AppImage presentation evidence')
            source_production_build(data['build'],flags)
            installation['appimage_candidate']=dict(artifact_sha256=installed_file_digest(image),
                render=evidence,accepted=False)
        if getattr(args,'host_snap',False):
            if args.platform!='LINUX-X64' or not ui or not flags['WITH_RHI_RENDERER']:
                raise ValueError('Snap qualification requires a native Linux x64 RHI UI host')
            project=directory/'snap-project'
            step([str(inventory.REPO_ROOT/'scripts/ubuntu-install/createRendererSnap.sh'),
                  str(relocated),str(project)],'snap-create')
            snaps=list(project.glob('*.snap'))
            if len(snaps)!=1:raise ValueError('Expected one renderer Snap')
            snap=snaps[0];name='librecad-renderer-ci'
            if Path('/snap/bin',name).exists():raise ValueError('Renderer Snap already installed')
            step(['sudo','snap','install','--dangerous','--devmode',str(snap)],'snap-install')
            try:
                report=directory/'snap-widget.json';png=directory/'snap-widget.png'
                smoke_env={k:v for k,v in clean.items() if not k.startswith(('LD_','QT_','PYTHON','VK_'))}
                smoke_env.update(QT_QPA_PLATFORM='xcb',PYTHONHOME='/__librecad_python_poison__',
                                 PYTHONPATH='/__librecad_python_poison__')
                xvfb=shutil.which('xvfb-run')
                if not xvfb:raise ValueError('Snap qualification requires xvfb-run')
                step([xvfb,'-a','/snap/bin/'+name,'--renderer=vulkan','--render-smoke=widget',
                      '--renderer-report='+str(report),'--render-output='+str(png)],'snap-widget',environment=smoke_env)
                evidence=validate_widget_smoke(report,png,args.platform,'software')
                data=read_json(report)
                if data.get('qpa')!='xcb' or any(data.get(k) is not True for k in ('exposed','submitted','recreated')):
                    raise ValueError('Missing Snap presentation evidence')
                source_production_build(data['build'],flags)
                installation['snap_candidate']=dict(artifact_sha256=installed_file_digest(snap),
                    render=evidence,accepted=False)
            finally:
                step(['sudo','snap','remove','--purge',name],'snap-remove')
        if getattr(args,'host_nsis',False):
            if not windows or not ui or not flags['WITH_RHI_RENDERER']:
                raise ValueError('NSIS qualification requires a native Windows RHI UI host')
            cpack=shutil.which('cpack')
            if not cpack or not shutil.which('makensis'):
                raise ValueError('NSIS qualification requires CPack and makensis')
            packages=directory/'nsis';packages.mkdir()
            step([cpack,'--config',str(build/'CPackConfig.cmake'),'-C','Release',
                  '-G','NSIS','-B',str(packages)],'nsis-create')
            installers=list(packages.glob('*.exe'))
            if len(installers)!=1:raise ValueError('Expected one NSIS installer')
            installer=installers[0]
            installed=directory/'nsis-installed'
            step([str(installer),'/S','/D='+str(installed)],'nsis-install')
            launcher=installed/'bin/librecad.exe'
            if not launcher.is_file():raise ValueError('NSIS launcher missing')
            report=directory/'nsis-widget.json';png=directory/'nsis-widget.png'
            smoke_env={k:v for k,v in clean.items() if not k.startswith(('QT_','PYTHON','LC_RENDERER_'))}
            smoke_env.update(PATH=os.pathsep.join((str(Path(os.environ['SystemRoot'])/'System32'),os.environ['SystemRoot'])),
                QT_QPA_PLATFORM='windows',LIBRECAD_REQUIRE_BUNDLED_PYTHON='1',
                PYTHONHOME='C:/__librecad_python_poison__',PYTHONPATH='C:/__librecad_python_poison__')
            step([str(launcher),'--renderer=vulkan','--render-smoke=widget',
                  '--renderer-report='+str(report),'--render-output='+str(png)],'nsis-widget',environment=smoke_env)
            data=read_json(report)
            evidence=validate_widget_smoke(report,png,args.platform,'software')
            if data.get('qpa')!='windows' or any(data.get(k) is not True for k in ('exposed','submitted','recreated')):
                raise ValueError('Missing NSIS presentation evidence')
            source_production_build(data['build'],flags)
            where=step([str(launcher),'--python-smoke'],'nsis-python',0 if python else 2,smoke_env)
            output=(where/'stdout.log').read_bytes();errors=(where/'stderr.log').read_bytes()
            if (python and b'Python runtime smoke passed:' not in output) or (
                    not python and b'Python runtime smoke is unavailable' not in errors):
                raise ValueError('Missing NSIS Python smoke evidence')
            installation['nsis_candidate']=dict(artifact_sha256=installed_file_digest(installer),
                launcher_sha256=installed_file_digest(launcher),render=evidence,python_enabled=python,accepted=False)
        if installed_host_files(build,relocated,stage,names,windows)!={k:v for k,v in installation.items() if k not in ('loads','render','python','bundle_candidate','appimage_candidate','nsis_candidate','snap_candidate')}:
            raise ValueError('Host install changed during execution')
    before=dict(helpers=helpers,inputs=inputs,graph=observed,objects=objects,artifacts=artifacts)
    after=dict(helpers=helper_digests(),inputs=production_inputs(hosts=True),
        graph=library_profile_graph(build,flags,hosts=True),objects=host_object_graph(build,flags),
        artifacts=library_artifacts(build,artifacts,types=('STATIC_LIBRARY','SHARED_LIBRARY','OBJECT_LIBRARY','EXECUTABLE')))
    changed={name:dict(before=before[name],after=value) for name,value in after.items() if value!=before[name]}
    if changed:
        (directory/'host-state-changes.json').write_text(json.dumps(changed,indent=2)+'\n')
        raise ValueError('Host inputs, graph or compiled artifacts changed during execution: '+', '.join(changed))
    record=dict(schema_version=1,evidence_kind='r1-host-source-build',phase_or_platform_accepted=False,
        platform=args.platform,profile=args.host_profile,host_kind=args.host_kind,options=flags,source_sha256=inputs,**helpers,
        source_revision=subprocess.check_output(['git','rev-parse','HEAD'],cwd=inventory.REPO_ROOT,text=True).strip(),
        commands=commands,observed=observed,ui_objects=objects,artifacts_sha256=artifacts,
        discovered_ids=discovered,executed_non_widget_ids=selection['required_ids'],test_origins=selection['origins'],
        executed_script_surface_ids=script_ids,unexecuted_widget_ids=sorted(set(selection['widget_ids'])-set(script_ids)),
        runtime_graphics_executed=widget_smoke is not None,cli_help_executed=cli,
        cli_format_rejections_executed=cli,
        installation=installation,installed_python_executed=bool(install and ui and python),widget_smoke=widget_smoke,cli_smoke=cli_smoke,
        legacy_smoke=legacy_smoke,
        profile_budget_seconds=1200,command_timeout_seconds=args.timeout)
    (directory/'host-build.json').write_text(json.dumps(record,indent=2)+'\n')
    print('R1 host source: PASS ('+args.host_kind+'/'+args.host_profile+', tests '+args.host_tests+'; not GUI/runtime acceptance); '+str(directory))
    return directory


def build_production_libraries(args):
    """Compile all eight GUI-less modes without discovering or running GTest."""
    if args.platform!=native_platform():raise ValueError('Production builds require the matching native platform')
    if args.app or args.build_dir or args.configuration or getattr(args,'_worker_directory',None):
        raise ValueError('Production builds require fresh owned trees, not a graphics/manifest test configuration')
    sdk=build_sdk_options(args.cmake_option);helpers=helper_digests();inputs=production_inputs()
    revision=subprocess.check_output(['git','rev-parse','HEAD'],cwd=inventory.REPO_ROOT,text=True).strip()
    args.report_dir.mkdir(parents=True,exist_ok=True)
    directory=Path(tempfile.mkdtemp(prefix='production-',dir=args.report_dir)).resolve()
    flags={k:False for k in ('WITH_QT_UI','WITH_LUACMDINTERFACE','WITH_PYTHONSCRIPT','WITH_CAIRO',
        'WITH_RHI_RENDERER','WITH_LEGACY_OPENGL_RENDERER','WITH_UNITTESTS','WITH_RENDERER_TESTS','WITH_RENDERING_UNITTESTS')}
    records=build_library_matrix(args,dict(configuration=dict(expected_options=flags)),sdk,directory,tests=False,inputs=inputs)
    for record in records:
        build=directory/'library-matrix'/record['profile']/'build'
        if (library_profile_graph(build,record['options'])!=record['observed'] or
                library_artifacts(build,record['artifacts_sha256'])!=record['artifacts_sha256']):
            raise ValueError('Production matrix inputs/artifacts changed')
    if helpers!=helper_digests() or inputs!=production_inputs():raise ValueError('Production source/helper changed during execution')
    record=dict(schema_version=1,evidence_kind='r1-production-build-matrix',phase_or_platform_accepted=False,
        runtime_tests_executed=False,platform=args.platform,source_revision=revision,source_sha256=inputs,
        **helpers,library_group=getattr(args,'library_group','all'),profiles=records)
    (directory/'production-build.json').write_text(json.dumps(record,indent=2)+'\n')
    print('R1 tests-OFF libraries: PASS ('+str(len(records))+' compile-only modes; no runtime acceptance); '+str(directory))
    return directory


def private_pch_contract(build):
    """Bind each opt-in target's own generated inputs and compiled cache."""
    targets=source_targets(build);result={}
    for name,(_,headers) in SOURCE_PRIVATE_PCH.items():
        target=targets[name];directory=(build/target['paths']['build']).resolve()
        if not directory.is_relative_to(build.resolve()):raise ValueError('Foreign private PCH target directory: '+name)
        owner=directory/'CMakeFiles'/(name+'.dir');owners=(owner,directory/(name+'.dir'))
        sources={(Path(s['path']) if Path(s['path']).is_absolute() else inventory.REPO_ROOT/s['path']).resolve()
            for s in target.get('sources',[])}
        raw=sorted(sources.intersection(owner/file for file in
            ('cmake_pch.hxx','Release/cmake_pch.hxx','cmake_pch.cxx','cmake_pch.hxx.cxx')))
        compiled=sorted(p for root in owners for p in root.rglob('cmake_pch*') if p.suffix in ('.pch','.gch'))
        header=next((p.read_bytes() for p in raw if p.name=='cmake_pch.hxx' and p.is_file()),b'')
        includes=re.findall(rb'^\s*#\s*include\s+([^\r\n]+)',re.sub(rb'/\*.*?\*/|//[^\r\n]*',b'',header,flags=re.S),re.M)
        cache_names=('cmake_pch.pch','cmake_pch.hxx.pch','cmake_pch.hxx.gch')
        if owner/'cmake_pch.cxx' in raw:cache_names+=('cmake_pch.cxx.pch',)
        if (len(raw)!=2 or {p.name for p in raw} not in
                ({'cmake_pch.hxx','cmake_pch.cxx'},{'cmake_pch.hxx','cmake_pch.hxx.cxx'}) or
                len(compiled)!=1 or compiled[0].name not in cache_names or
                any(p.is_symlink() or not p.is_file() or not p.stat().st_size for p in raw+compiled) or
                any(not p.resolve().is_relative_to(owner) for p in raw) or
                any(not any(p.resolve().is_relative_to(root) for root in owners) for p in compiled) or
                includes!=[header.encode() for header in headers]):
            raise ValueError('Missing/foreign private PCH inputs or compiled output: '+name)
        result[name]={kind:{p.relative_to(build.resolve()).as_posix():sha256(p.read_bytes()) for p in paths}
            for kind,paths in (('generated_sha256',raw),('compiled_sha256',compiled))}
    return result


def build_rhi_source(args):
    """Build the current GUI-less tuple using installed providers, never dependencies."""
    matrix=getattr(args,'library_matrix',False)
    if args.app or args.build_dir or (args.case_cmake_option and not matrix) or getattr(args,'_worker_directory',None):
        raise ValueError('Source build requires a fresh owned tree, not an app/build directory or case overrides')
    probe=argparse.Namespace(**vars(args));probe.app=Path('not-built');probe.build_dir=Path('not-built')
    selected=rhi_selection(probe);options=selected['configuration']['expected_options']
    cli = getattr(args,'r4_cli',False)
    if (any(options[k] for k in ('WITH_QT_UI','WITH_LEGACY_OPENGL_RENDERER','WITH_CAIRO')) or
            options['WITH_LUACMDINTERFACE'] != cli or (options['WITH_PYTHONSCRIPT'] and not cli)):
        raise ValueError('Source build requires the GUI-less RHI or R4 CLI profile; host/dual gates remain separate')
    sdk=build_sdk_options(args.cmake_option);helpers=helper_digests();header_inputs=cpu_header_inputs();inputs=production_inputs()
    cmake=Path(args.cmake or shutil.which('cmake') or '').resolve(strict=True)
    args.report_dir.mkdir(parents=True,exist_ok=True)
    directory=Path(tempfile.mkdtemp(prefix='source-',dir=args.report_dir)).resolve();build=directory/'build'
    libraries=build_library_matrix(args,selected,sdk,directory,inputs=inputs) if matrix else []
    query=build/'.cmake/api/v1/query/client-renderer-source';query.mkdir(parents=True);(query/'codemodel-v2').touch()
    env={k:v for k,v in os.environ.items() if not k.startswith('GTEST_') and k not in
         ('DISPLAY','XAUTHORITY','WAYLAND_DISPLAY','WAYLAND_SOCKET')}
    env['SOURCE_DATE_EPOCH']=str(int(time.time()))
    # Reserve the unchanged command cap for the RHI test run after source preparation.
    profile_budget=1200
    source_build_budget=profile_budget-args.timeout
    deadline=time.monotonic()+source_build_budget;commands=[]
    def step(command,name):
        where=directory/name;where.mkdir()
        remaining=deadline-time.monotonic()
        if remaining<=0:raise ValueError('Source build deadline expired; logs in '+str(directory))
        commands.append(run_command(command,where,min(args.timeout,remaining),env))
    flags=dict(options,WITH_PERSISTENCE=False,WITH_LIBOPENCAD=False,WITH_DOCUMENTATION=False,
               WITH_COVERAGE=False,TINYSPLINE_BUILD_EXAMPLES=False)
    command=[str(cmake),'-S',str(inventory.REPO_ROOT),'-B',str(build),'-DCMAKE_BUILD_TYPE=Release',
             '-DCMAKE_CONFIGURATION_TYPES=Release','-DCMAKE_INSTALL_PREFIX='+str(directory/'stage')]
    if args.generator:command+=['-G',args.generator]
    command+=['-D'+k+'='+v for k,v in sdk.items()]
    command+=['-D'+k+':BOOL='+('ON' if v else 'OFF') for k,v in flags.items()]
    command+=['-DCMAKE_DISABLE_FIND_PACKAGE_'+p+'=ON' for p in ('Qt5','GLEW','glew','glfw3','glm','libdxfrw')]
    step(command,'configure')
    checks=source_check_graph(build)
    workers='10' if sys.platform=='darwin' and platform.machine().lower() in ('x86_64','amd64') else source_parallelism()
    # Cold Linux R4 builds can hit the command cap just before the test link.
    # Build the same graph in dependency order under the shared source deadline.
    prerequisites=('lckernel','lcviewernoqt','lcrenderer_rhi') if cli and sys.platform.startswith('linux') else ()
    targets=(*prerequisites,*checks['required_targets'],'lcrenderer_source_checks')
    for target in targets:
        step([str(cmake),'--build',str(build),'--config','Release','--target',target,'--parallel',workers],
             'compile-'+target)
    executable=build/'bin'/('lcunittest'+('.exe' if sys.platform=='win32' else ''))
    binary=sha256(executable.read_bytes());step([str(executable),'--gtest_list_tests'],'cpu-discovery')
    # Only remove lcunittest's established one-line version banner, not noise
    # or individual tests. Every discovered test must execute without a skip.
    listing=(directory/'cpu-discovery/stdout.log').read_bytes()
    listing=re.sub(br'^LibreCAD v[^\r\n]+\r?\n',b'',listing,count=1)
    discovered=gtest_discovery(listing);require_tga_tests(discovered);require_glew_tests(discovered);require_lifetime_tests(discovered);xml=directory/'cpu-tests/tests.xml'
    step([str(executable),'--gtest_output=xml:'+str(xml)],'cpu-tests')
    tests=gtest_results(xml.read_bytes(),discovered)
    if libraries and discovered!=libraries[0]['cpu_ids']:
        raise ValueError('RHI and library profiles compiled out different CPU IDs')
    if (sha256(executable.read_bytes())!=binary or helper_digests()!=helpers or cpu_header_inputs()!=header_inputs or
            production_inputs()!=inputs or source_check_graph(build)!=checks):
        raise ValueError('Source CPU executable/helper changed during execution')
    artifacts={str(p.relative_to(directory)):sha256(p.read_bytes()) for p in directory.rglob('*')
        if p.is_file() and not p.is_symlink() and (p.suffix in ('.log','.json','.xml','.jsonl') or p.name=='CMakeCache.txt')}
    record=dict(schema_version=1,evidence_kind='r1-source-build',phase_or_platform_accepted=False,
        configuration=selected['configuration_id'],**helpers,commands=commands,options=flags,
        cpu_discovered_ids=discovered,cpu_executed_ids=sorted(tests),cpu_binary_sha256=binary,
        cmake=str(cmake),cmake_sha256=sha256(cmake.read_bytes()),artifacts_sha256=artifacts,library_matrix=libraries,
        library_group=getattr(args,'library_group','all'),source_sha256=inputs,
        profile_budget_seconds=profile_budget,source_build_budget_seconds=source_build_budget,
        command_timeout_seconds=args.timeout,
        cpu_headers=cpu_header_contract(build,True),cpu_header_sources_sha256=header_inputs,source_checks=checks,
        private_pch=private_pch_contract(build))
    (directory/'source-build.json').write_text(json.dumps(record,indent=2)+'\n')
    args.build_dir=build;args.app=build/'bin'/('lcrenderertest'+('.exe' if sys.platform=='win32' else ''))
    return directory


def case_observations(selection, tests, property_prefix):
    """Compare recorded values with the selected fixture, preserving JSON types."""
    corpus = inventory.read_json(inventory.REPO_ROOT / selection['fixtures']['contracts']['path'])['datasets']
    observed = {}
    for row in selection['requirements']:
        props = tests.get(row['test'], {})
        if props.get(property_prefix + '_case') != row['id']:
            raise ValueError('Missing or misbound case: ' + row['id'])
        actual = inventory._json_bytes(props.get(property_prefix + '_observations', '').encode())
        assertions = corpus[row['dataset']][row['variant']]['assertions']
        if set(actual) != {a['observed'] for a in assertions}:
            raise ValueError('Missing/extra case observations: ' + row['id'])
        for assertion in assertions:
            target = assertion['expected']
            value = selection['configuration'][target['value']] if target['type'] == 'configuration' else target['value']
            if row['dataset'] in ('text','mtext','image') and assertion['oracle']=='model-error':
                actual_value=actual[assertion['observed']]
                limit=selection['oracles']['model-error']['limit']
                def within(a,b):
                    if isinstance(b,list):
                        return isinstance(a,list) and len(a)==len(b) and all(within(x,y) for x,y in zip(a,b))
                    return type(a) in (int,float) and abs(a-b)<=limit
                if not within(actual_value,value):
                    raise ValueError('Case observation violates fixture: ' + row['id'] + '/' + assertion['observed'])
                continue
            if json.dumps(actual[assertion['observed']], sort_keys=True) != json.dumps(value, sort_keys=True):
                raise ValueError('Case observation violates fixture: ' + row['id'] + '/' + assertion['observed'])
        observed[row['id']] = actual
    return observed


@contextlib.contextmanager
def legacy_smoke_application(app, directory, environment):
    """Use the pinned software WGL provider for the isolated Windows legacy process."""
    if sys.platform != 'win32':
        yield app, environment, None
        return
    from restore_renderer_mesa_windows import checked_pin, verify
    root = environment.get('R1_MESA_ROOT')
    if not root:
        raise ValueError('Windows legacy smoke requires the pinned Mesa provider')
    provider = Path(root)
    pin = checked_pin()
    verify(provider, pin)
    app_hash = sha256(app.read_bytes())
    # GLEW imports opengl32.dll directly. Stage the complete WGL pair
    # beside the isolated executable so Qt and GLEW share one provider.
    with tempfile.TemporaryDirectory(prefix='legacy-wgl-', dir=directory) as temp:
        staged = Path(temp) / app.name
        shutil.copy2(app, staged)
        for name, item in pin['files'].items():
            library = Path(temp) / name
            shutil.copy2(provider / name, library)
            if sha256(library.read_bytes()) != item['sha256']:
                raise ValueError('Windows legacy smoke staging changed its inputs')
        if sha256(staged.read_bytes()) != app_hash:
            raise ValueError('Windows legacy smoke executable changed')
        env = dict(environment, QT_OPENGL='software', QT_OPENGL_DLL='opengl32', GALLIUM_DRIVER='llvmpipe',
                   PATH=os.pathsep.join(filter(None, (str(app.parent), environment.get('PATH')))))
        yield staged, env, dict(provider='mesa-wgl', version=pin['version'], files=pin['files'])
        verify(provider, pin)
        if sha256(app.read_bytes()) != app_hash:
            raise ValueError('Windows legacy smoke inputs changed during execution')


def run_legacy_contracts(args, host=None):
    """Run each legacy widget case in its own native application process."""
    selection=inventory.select_case_requirements(inventory.validate_case_manifest(),'R4',args.configuration)
    selection=dict(selection,requirements=[r for r in selection['requirements'] if r['dataset']=='legacy-compatibility'])
    config=selection['configuration']
    if (config['platform']!=native_platform() or config['backend']!='legacy-opengl' or config['device']!='any' or
            config['mode']!='widget' or config['artifact']!='source' or args.backend!=config['backend'] or
            args.device!='any' or args.mode!='widget' or args.expected_qpa!=config['qpa'] or
            {r['variant'] for r in selection['requirements']}!={'ordinary','empty','limit'} or
            args.build_source or args.r4_cli or args.r4_canvas or args.expect_failure or args.weston or
            any(getattr(args,k,None) for k in ('provider_prefix','icd_manifest','vulkan_validation_manifest',
                'vulkan_validation_library','expected_revision','expected_arch','expected_dpr','weston_prefix','weston_input_tool')) or
            (sys.platform=='linux' and (config['qpa']!='xcb' or not args.xvfb_run))):
        raise ValueError('Legacy smoke requires the matching native source widget profile and display')
    corpus=inventory.read_json(inventory.REPO_ROOT/selection['fixtures']['contracts']['path'])['datasets']['legacy-compatibility']
    build_dir=host['build'] if host else args.build_dir
    app=(build_dir/'bin'/('librecad.exe' if sys.platform=='win32' else 'librecad')).resolve(strict=True)
    if not host and args.app.resolve(strict=True)!=app:
        raise ValueError('Legacy smoke requires the selected build application')
    before=sha256(app.read_bytes());helpers=helper_digests()
    report_dir=host['directory'] if host else args.report_dir
    report_dir.mkdir(parents=True,exist_ok=True)
    directory=Path(tempfile.mkdtemp(prefix='legacy-',dir=report_dir)).resolve()
    env=dict(host['env'] if host else os.environ,QT_QPA_PLATFORM=config['qpa'],
             LIBRECAD_SETTINGS_DIR=str(directory/'settings'))
    commands=[];props={};builds=[];provider=None
    for row in selection['requirements']:
        variant=row['variant'];report=directory/(variant+'.json')
        inputs=corpus[variant]['inputs']
        expected={'ordinary':{'renderer-request':('text','none','legacy-opengl'),
                              'compatibility-release':('boolean','none',True)},
                  'empty':{'renderer-request':('text','none','legacy-opengl'),
                           'document-entity-count':('integer','count',0)},
                  'limit':{'fault':('text','none','compiled-out-legacy-request')}}[variant]
        if inputs!={k:dict(type=t,unit=u,value=v) for k,(t,u,v) in expected.items()}:
            raise ValueError('Unsupported legacy fixture inputs')
        request=inputs.get('renderer-request',{}).get('value','legacy-opengl')
        command=[str(app),'--renderer='+request,'--render-smoke=legacy','--legacy-case='+variant,
                 '--renderer-report='+str(report)]
        with legacy_smoke_application(app,directory,env) as (executable,smoke_env,provider):
            command[0]=str(executable)
            if sys.platform=='linux':
                xvfb=shutil.which('xvfb-run') if host else args.xvfb_run
                if not xvfb:raise ValueError('Legacy widget smoke requires xvfb-run')
                xvfb=Path(xvfb)
                command=[str(xvfb.resolve(strict=True)),'-a',*command]
            if host:
                host['step'](command,'legacy-'+variant,environment=smoke_env)
                commands.append(dict(command=command))
            else:
                where=directory/variant;where.mkdir()
                commands.append(run_command(command,where,args.timeout,smoke_env))
        data=read_json(report)
        if data.get('schema')!=1 or data.get('kind')!='legacy-compatibility' or data.get('case')!=variant:
            raise ValueError('Invalid legacy widget report')
        builds.append(source_production_build(data.get('build'),host['flags'] if host else config['expected_options']))
        props[row['test']]=dict(r4_case=row['id'],r4_observations=json.dumps(data['observations']))
    observations=case_observations(selection,props,'r4')
    if any(b!=builds[0] for b in builds) or sha256(app.read_bytes())!=before or helper_digests()!=helpers:
        raise ValueError('Legacy widget inputs changed during execution')
    (directory/'checks.json').write_text(json.dumps(dict(schema_version=1,evidence_kind='host-legacy-widget' if host else 'r4-legacy-widget',
        phase_or_platform_accepted=False,configuration=selection['configuration_id'] if not host else None,
        oracle_configuration=selection['configuration_id'],app_sha256=before,
        build=builds[0],observations=observations,commands=commands,provider=provider,**helpers),indent=2)+'\n')
    print('R4 legacy widget contracts: PASS; '+str(directory))
    return dict(report=str(directory/'checks.json'),sha256=sha256((directory/'checks.json').read_bytes()))


def rhi_results(args, directory, selection):
    discovered = gtest_discovery(inventory._bounded_bytes(directory / 'discovery.txt',2*1024*1024))
    tests = gtest_results(inventory._bounded_bytes(directory / 'tests.xml',8*1024*1024), discovered)
    required = {r['test']:r for r in selection['requirements']}
    if not required.keys() <= tests.keys():
        raise ValueError('Required manifest GTest is missing')
    canvas = getattr(args, 'r4_canvas', False)
    cli = getattr(args, 'r4_cli', False)
    text = getattr(args, 'r3_text', False)
    focused = canvas or cli or text
    smoke = frozenset() if focused else RHI_SOURCE_SMOKE_IDS
    if focused and set(discovered) != set(required):
        raise ValueError('R4 discovery differs from required IDs')
    if not smoke <= tests.keys():
        raise ValueError('Required RHI source-smoke GTest is missing')
    config = selection['configuration']
    prefix = args.provider_prefix.resolve(strict=True)
    cli_path = (args.build_dir/'bin'/('luacmdinterface.exe' if sys.platform=='win32' else 'luacmdinterface')).resolve(strict=True) if cli else None
    cli_digest = sha256(cli_path.read_bytes()) if cli else None
    shader_dir = args.build_dir.resolve(strict=True) / 'lcrenderer/rhi/.qsb'
    shader_hash = sha256(b''.join((shader_dir / name).read_bytes() for name in
        ('triangles.vert.qsb','triangles.frag.qsb','triangles_straight.frag.qsb',
         'analytic_line.vert.qsb','analytic_line.frag.qsb',
         'coverage_boundary.vert.qsb','coverage_boundary.frag.qsb','image.vert.qsb','image.frag.qsb')))
    corpus = inventory.read_json(inventory.REPO_ROOT / selection['fixtures']['contracts']['path'])['datasets']
    observations, builds, modules, attestations = {}, [], [], []
    for name, props in tests.items():
        if 'rhi_case' in props and (name not in required or props['rhi_case'] != required[name]['id']):
            raise ValueError('Foreign/misbound RHI case observation')
        if name not in required and name not in smoke:
            continue
        row = required.get(name)
        if getattr(args,'r3_text',False) and row and props.get('r3_case') != row['id']:
            raise ValueError('R3 text case binding mismatch')
        if cli and (props.get('r4_cli_path') != str(cli_path) or props.get('r4_cli_sha256') != cli_digest):
            raise ValueError('R4 CLI test executed a different production binary')
        build = inventory._json_bytes(props.get('rhi_build', '').encode())
        fields = {'schema_version','evidence_kind','rhi_inputs','rhi_inputs_sha256','compiler','revision','git_dirty','qt','qsb',
                  'qsb_sha256','private_headers','options'}
        revision = subprocess.check_output(['git','rev-parse','HEAD'],cwd=inventory.REPO_ROOT,text=True).strip()
        dirty = bool(subprocess.check_output(['git','status','--porcelain','--untracked-files=normal'],cwd=inventory.REPO_ROOT))
        if (set(build) != fields or type(build['schema_version']) is not int or build['schema_version'] != 1 or
                build['evidence_kind'] != 'rhi-test-build-inputs' or
                json.dumps(build['options'],sort_keys=True) != json.dumps(config['expected_options'],sort_keys=True) or
                build['revision'] != revision or args.expected_revision not in (None,revision) or
                type(build['git_dirty']) is not bool or build['git_dirty'] != dirty or
                not isinstance(build['compiler'],str) or not build['compiler'].strip() or
                not re.fullmatch(r'6\.(?:[89]|[1-9][0-9])\.\d+', build['qt'])):
            raise ValueError('Missing/mismatched RHI build identity/options')
        inputs = build['rhi_inputs']
        entries = re.findall(r'^([0-9a-f]{64})  ([a-zA-Z0-9_./-]+)\n', inputs, re.M)
        paths = [p for _,p in entries]
        if (''.join(h+'  '+p+'\n' for h,p in entries) != inputs or paths != sorted(set(paths)) or
                not RHI_REQUIRED_INPUTS <= set(paths) or
                sha256(inputs.encode()) != build['rhi_inputs_sha256']):
            raise ValueError('Malformed/incomplete RHI input manifest')
        for digest, path in entries:
            p = (inventory.REPO_ROOT / path).resolve(strict=True)
            if '..' in Path(path).parts or not p.is_relative_to(inventory.REPO_ROOT) or sha256(p.read_bytes()) != digest:
                raise ValueError('RHI source differs from the compiled input: ' + path)
        qsb = Path(build['qsb']).resolve(strict=True)
        if not qsb.is_relative_to(prefix) or sha256(qsb.read_bytes()) != build['qsb_sha256']:
            raise ValueError('RHI shader baker differs from the build provider')
        headers = build['private_headers']
        if not isinstance(headers,dict) or len(headers) != 4 or {Path(p).name for p in headers} != {
                'qrhi.h','qrhi_platform.h','qshaderdescription.h','qshaderdescription_p.h'}:
            raise ValueError('Missing declared private Qt header identity')
        for path,digest in headers.items():
            p=Path(path).resolve(strict=True)
            if not p.is_relative_to(prefix) or sha256(p.read_bytes()) != digest:
                raise ValueError('Foreign/changed declared private Qt header')
        loaded = inventory._json_bytes(props.get('rhi_qt_modules', '').encode())
        if not isinstance(loaded, dict) or not 2 <= len(loaded) <= 64:
            raise ValueError('Missing/bounded loaded Qt module identity')
        for path,digest in loaded.items():
            p = Path(path).resolve(strict=True)
            if not p.is_relative_to(prefix) or Path(path) != p or sha256(p.read_bytes()) != digest:
                raise ValueError('Foreign/changed loaded Qt module')
        if not all(any(re.search(r'Qt6?'+part, p) for p in loaded) for part in ('Core','Gui')):
            raise ValueError('Loaded Qt Core/Gui modules missing')
        expected_arch = 'arm64' if config['platform'].endswith('ARM64') else 'x86_64'
        expected = {'rhi_api':config['backend'],'rhi_device_class':config['device'], 'rhi_qpa':config['qpa'],
                    'rhi_qt':build['qt'],'rhi_shader_sha256':shader_hash,
                    'rhi_fixture_sha256':selection['fixtures'][row['fixture'] if row else 'contracts']['sha256'],
                    'rhi_arch':expected_arch,'rhi_build_arch':expected_arch}
        if row and not focused: expected['rhi_case'] = row['id']
        if any(props.get(k) != v for k,v in expected.items()) or not props.get('rhi_device','').strip():
            raise ValueError('RHI API/device/QPA/architecture/input identity mismatch')
        if props.get('rhi_metal_registry_class') in ('AppleParavirtAccelerator','AppleParavirtGPU') and config['device'] != 'virtual':
            raise ValueError('Native virtual Metal cannot qualify hardware/software')
        if config['device'] == 'virtual':
            registry = props.get('rhi_metal_registry_id', '')
            identity = (config['platform'],props.get('rhi_metal_registry_class'),props.get('rhi_qrhi_device_type'))
            if (config['backend'] != 'metal' or identity not in (
                    ('MAC-X64','AppleParavirtAccelerator','0'),('MAC-X64','AppleParavirtAccelerator','4'),
                    ('MAC-ARM64','AppleParavirtGPU','1')) or
                    not re.fullmatch(r'[1-9][0-9]{0,19}', registry) or int(registry) > 2**64-1):
                raise ValueError('Missing/mismatched selected native virtual Metal attestation')
            attestations.append((props['rhi_qrhi_device_type'], registry, props['rhi_metal_registry_class'], props['rhi_device']))
        builds.append(build); modules.append(loaded)
        if row is None:
            continue # Native source regression; it must not claim an R2 case.
        if focused:
            continue  # Shared R4 observation validation below.
        actual = inventory._json_bytes(props.get('rhi_observations', '').encode())
        assertions = corpus[row['dataset']][row['variant']]['assertions']
        if set(actual) != {a['observed'] for a in assertions}:
            raise ValueError('Missing/extra RHI observations')
        for assertion in assertions:
            target = assertion['expected']
            value = config[target['value']] if target['type'] == 'configuration' else target['value']
            if json.dumps(actual[assertion['observed']],sort_keys=True) != json.dumps(value,sort_keys=True):
                raise ValueError('RHI observation violates fixture: ' + assertion['observed'])
        if row['variant'] == 'ordinary' and props.get('rhi_indexed_draw_count') != '1':
            raise ValueError('RHI quad did not issue an indexed draw')
        if row['variant'] == 'limit' and (props.get('rhi_texture_limit') != '4' or int(props.get('rhi_texture_size_max','0')) <= 4):
            raise ValueError('RHI limit case must observe injected policy, not physical exhaustion')
        observations[row['id']] = actual
    if any(b != builds[0] for b in builds) or any(m != modules[0] for m in modules):
        raise ValueError('Inconsistent provider/build across required cases')
    if attestations and any(a != attestations[0] for a in attestations):
        raise ValueError('Inconsistent selected native virtual Metal device across required cases')
    if focused:
        observations = case_observations(selection, tests, 'r3' if text else 'r4')
    return dict(configuration_id=selection['configuration_id'], configuration=config,
                manifest_sha256=selection['manifest_sha256'], required_ids=sorted(observations),
                source_smoke_ids=sorted(smoke),
                discovered_ids=discovered, executed_ids=sorted(tests), observations=observations,
                build=builds[0], loaded_qt_sha256=modules[0], shader_sha256=shader_hash,
                observed_devices={row['id']:tests[row['test']]['rhi_device'] for row in selection['requirements']},
                native_device_attestations={row['id']:{key:tests[row['test']].get(key,'') for key in
                    ('rhi_qrhi_device_type','rhi_metal_registry_id','rhi_metal_registry_class')}
                    for row in selection['requirements']})


def rhi_test_commands(app, directory, selection, focused):
    # Focused suites run only reviewed IDs. R1 excludes separately bound suites.
    test_filter = ':'.join(r['test'] for r in selection['requirements']) if focused else '-RenderApplicationCheck.*:RenderCliTest.*:RenderTextTest.*:RenderImageTest.*'
    return [[str(app),'--gtest_list_tests','--gtest_filter='+test_filter],
            [str(app),'--gtest_output=xml:'+str(directory/'tests.xml'),'--gtest_filter='+test_filter]]


def rhi_icds(args):
    if args.device == 'software':
        forced = os.environ.get('VK_DRIVER_FILES') or os.environ.get('VK_ICD_FILENAMES','')
        if not args.icd_manifest or {Path(p).resolve(strict=True) for p in forced.split(os.pathsep) if p} != {p.resolve(strict=True) for p in args.icd_manifest}:
            raise ValueError('RHI software proof requires exactly declared forced ICD manifests')
    return [dict(path=str(p.resolve(strict=True)),sha256=sha256(p.read_bytes())) for p in args.icd_manifest]


def run_rhi(args):
    selection = rhi_selection(args)
    validation, helpers = validation_inputs(args), helper_digests()
    icds = rhi_icds(args)
    if sys.platform == 'linux' and (not validation or not args._worker_directory):
        raise ValueError('R1 Linux requires core/sync validation and the owned display supervisor')
    app = args.app.resolve(strict=True)
    binary_hash = sha256(app.read_bytes())
    cli_path = args.build_dir / 'bin' / ('luacmdinterface.exe' if sys.platform == 'win32' else 'luacmdinterface')
    if getattr(args, 'r4_cli', False) and app != (args.build_dir / 'bin' / app.name).resolve(strict=True):
        raise ValueError('R4 CLI test must belong to the selected build tree')
    cli_hash = sha256(cli_path.read_bytes()) if getattr(args, 'r4_cli', False) else None
    args.report_dir.mkdir(parents=True, exist_ok=True)
    worker = args._worker_directory
    if worker:
        directory = worker.resolve(strict=True)
        if (worker.is_symlink() or directory.parent != args.report_dir.resolve() or not directory.name.startswith('run-') or
                {p.name for p in directory.iterdir()} != {'launcher.stdout.log','launcher.stderr.log'}):
            raise ValueError('RHI worker requires its fresh supervisor-owned directory')
        (directory / 'display.json').write_text(json.dumps(capture_display(os.environ),indent=2)+'\n')
    else:
        directory = Path(tempfile.mkdtemp(prefix='run-',dir=args.report_dir)).resolve()
    session = WestonSession(directory,args.weston,args.weston_prefix,args.weston_backend,None) if args.weston else None
    deadline = time.monotonic() + args.timeout
    with session if session else contextlib.nullcontext():
        env = {k:v for k,v in (session.client_env if session else os.environ).items() if not k.startswith('GTEST_')}
        env.update(LC_RENDERER_EXPECT_API=args.backend,LC_RENDERER_EXPECT_DEVICE=args.device,QT_QPA_PLATFORM=args.expected_qpa,
                   LC_RENDERER_CONTRACT_PATH=str(inventory.REPO_ROOT / selection['fixtures']['contracts']['path']))
        if validation:
            env = validation_environment(validation,directory,env)
        canvas = getattr(args, 'r4_canvas', False)
        cli = getattr(args, 'r4_cli', False)
        text=getattr(args,'r3_text',False)
        commands = rhi_test_commands(app, directory, selection, canvas or cli or text)
        for command,names in zip(commands,(('discovery.txt','discovery.stderr.log'),('stdout.log','stderr.log'))):
            try:
                result = subprocess.run(command,env=env,capture_output=True,timeout=max(0.1,deadline-time.monotonic()))
            except subprocess.TimeoutExpired as error:
                for name,data in zip(names,(error.stdout,error.stderr)):
                    (directory/name).write_bytes(data or b'')
                raise ValueError('RHI tests timed out; logs in '+str(directory)) from error
            for name,data in zip(names,(result.stdout,result.stderr)): (directory/name).write_bytes(data)
            if result.returncode:
                raise ValueError('RHI tests exited {}; logs in {}'.format(result.returncode,directory))
            if command == commands[0]:
                discovered = gtest_discovery(result.stdout)
                required = {r['test'] for r in selection['requirements']}
                if (canvas or cli or text) and set(discovered) != required:
                    raise ValueError('R4 filtered discovery differs from required IDs')
                if not (required | (set() if canvas or cli or text else RHI_SOURCE_SMOKE_IDS)) <= set(discovered):
                    raise ValueError('Required manifest test compiled out')
    result = rhi_results(args,directory,selection)
    if (sha256(app.read_bytes()) != binary_hash or
            (cli_hash is not None and sha256(cli_path.read_bytes()) != cli_hash) or helper_digests() != helpers or
            rhi_selection(args) != selection or rhi_icds(args) != icds):
        raise ValueError('RHI executable/helpers/selection changed during execution')
    evidence = dict(schema_version=1,evidence_kind='r3-text-contract-runner' if text else 'r4-cli-contract-runner' if cli else 'r4-canvas-contract-runner' if canvas else 'r1-rhi-contract-runner',phase_or_platform_accepted=False,
                    app_sha256=binary_hash,commands=commands,**helpers,rhi=result,software_icds=icds,
                    **({'cli_sha256':cli_hash} if cli else {}),
                    vulkan_validation=validate_vulkan_validation(validation,directory),
                    host=dict(system=platform.system(),release=platform.release(),machine=platform.machine()))
    if session:
        evidence['wayland_compositor'] = session.record
    allowed = {'discovery.txt','discovery.stderr.log','tests.xml','stdout.log','stderr.log'}
    if validation: allowed.add('vk_layer_settings.txt')
    if worker: allowed.update(('display.json','launcher.stdout.log','launcher.stderr.log'))
    if session: allowed.update(session.files)
    if any(p.name not in allowed or not p.is_file() or p.is_symlink() for p in directory.iterdir()):
        raise ValueError('Unreported RHI output in the fresh evidence directory')
    evidence['artifacts_sha256'] = {p.name:sha256(p.read_bytes()) for p in directory.iterdir() if p.is_file() and
                                    p.name not in ('launcher.stdout.log','launcher.stderr.log')}
    (directory/('candidate.json' if worker else 'checks.json')).write_text(json.dumps(evidence,indent=2)+'\n')
    print(('R3 text contracts' if text else 'R4 CLI contracts' if cli else 'R4 canvas contracts' if canvas else 'R1 RHI contracts') + ': {} ({} required, {} executed); {}'.format(
        'candidate awaiting cleanup' if worker else 'PASS',len(selection['requirements']),len(result['executed_ids']),directory))
    return directory


def finish_rhi(args, directory, validation, helpers, record):
    validate_scope(record)
    candidate = directory / 'candidate.json'
    evidence = read_json(candidate)
    app = str(args.app.resolve(strict=True))
    canvas = getattr(args, 'r4_canvas', False)
    cli = getattr(args, 'r4_cli', False)
    text = getattr(args, 'r3_text', False)
    commands = rhi_test_commands(app, directory, rhi_selection(args), canvas or cli or text)
    cli_path = args.build_dir / 'bin' / ('luacmdinterface.exe' if sys.platform == 'win32' else 'luacmdinterface')
    if (type(evidence.get('schema_version')) is not int or evidence['schema_version'] != 1 or
            evidence.get('evidence_kind') != ('r3-text-contract-runner' if text else 'r4-cli-contract-runner' if cli else 'r4-canvas-contract-runner' if canvas else 'r1-rhi-contract-runner') or evidence.get('phase_or_platform_accepted') is not False or
            evidence.get('host') != dict(system=platform.system(),release=platform.release(),machine=platform.machine()) or
            evidence.get('commands') != commands or
            (cli and evidence.get('cli_sha256') != sha256(cli_path.read_bytes())) or
            helper_digests() != helpers or any(evidence.get(k) != v for k,v in helpers.items()) or
            sha256(args.app.resolve(strict=True).read_bytes()) != evidence.get('app_sha256') or
            rhi_results(args,directory,rhi_selection(args)) != evidence.get('rhi') or
            rhi_icds(args) != evidence.get('software_icds') or
            validation_inputs(args) != validation or
            validate_vulkan_validation(validation,directory) != evidence.get('vulkan_validation')):
        raise ValueError('RHI inputs/results changed during supervised cleanup')
    required = {'discovery.txt','discovery.stderr.log','tests.xml','stdout.log','stderr.log','display.json'}
    if validation: required.add('vk_layer_settings.txt')
    if not required <= evidence['artifacts_sha256'].keys():
        raise ValueError('Missing retained RHI artifacts')
    for name,digest in evidence['artifacts_sha256'].items():
        if Path(name).name != name or sha256((directory/name).read_bytes()) != digest:
            raise ValueError('RHI artifact changed during supervised cleanup')
    expected = set(evidence['artifacts_sha256']) | {'candidate.json','processes.json','launcher.stdout.log','launcher.stderr.log'}
    if {p.name for p in directory.iterdir()} != expected or any(not p.is_file() or p.is_symlink() for p in directory.iterdir()):
        raise ValueError('Unexpected RHI output after supervised cleanup')
    evidence['process_scope'] = record
    for name in ('processes.json','launcher.stdout.log','launcher.stderr.log'):
        evidence['artifacts_sha256'][name] = sha256((directory/name).read_bytes())
    candidate.write_text(json.dumps(evidence,indent=2)+'\n')
    candidate.replace(directory/'checks.json')
    print(('R3 text contracts' if text else 'R4 CLI contracts' if cli else 'R4 canvas contracts' if canvas else 'R1 RHI contracts') + ': PASS ({} required, {} executed; all owned descendants reaped); {}'.format(
        len(evidence['rhi']['required_ids']),len(evidence['rhi']['executed_ids']),directory))
    return directory


def run_isolated(args, argv):
    if sys.platform != 'linux' or args.backend != 'vulkan' or args.expected_qpa not in ('xcb', 'wayland'):
        raise ValueError('Isolated display requires Linux Vulkan and explicit XCB/Wayland QPA')
    if args.expected_qpa == 'wayland' and not args.weston:
        raise ValueError('Isolated Wayland requires a managed compositor')
    validation = validation_inputs(args)
    helpers = helper_digests()
    args.report_dir.mkdir(parents=True, exist_ok=True)
    directory = Path(tempfile.mkdtemp(prefix='run-', dir=args.report_dir)).resolve()
    launcher = args.xvfb_run.resolve(strict=True)
    tools = [launcher]
    for name in ('Xvfb', 'xauth'):
        tool = shutil.which(name)
        if not tool:
            raise ValueError('Missing isolated display tool: ' + name)
        tools.append(Path(tool))
    worker = [sys.executable, '-B', str(Path(__file__).resolve()), *without_launcher(argv),
              '--_worker-directory', str(directory)]
    env = os.environ.copy()
    for name in ('DISPLAY', 'XAUTHORITY', 'WAYLAND_DISPLAY', 'WAYLAND_SOCKET'):
        env.pop(name, None)
    env['QT_QPA_PLATFORM'] = args.expected_qpa
    record, runtime = {}, None
    try:
        with tempfile.TemporaryDirectory(prefix='lc-xvfb-', dir='/tmp') as runtime:
            auth = Path(runtime) / 'Xauthority'
            auth.touch(mode=0o600)
            command = [str(launcher), '-a', '--auth-file=' + str(auth),
                       '-s', '-screen 0 2304x1792x24 -nolisten tcp', *worker]
            record = supervise(command, directory, args.timeout + 20, env, tools)
    except BaseException as error:
        record.setdefault('errors', []).append(type(error).__name__ + ': ' + str(error))
    finally:
        record['runtime_directory_removed'] = runtime is not None and not Path(runtime).exists()
        record['display_files_retired'] = False
        if (directory / 'display.json').is_file():
            try:
                record['display'] = read_json(directory / 'display.json')
                validate_display_retired(record['display'], record)
                record['display_files_retired'] = True
            except (OSError, ValueError, TypeError, KeyError) as error:
                record.setdefault('errors', []).append('display cleanup: ' + str(error))
        (directory / 'processes.json').write_text(json.dumps(record, indent=2) + '\n')
    try:
        validate_scope(record)
    except ValueError as error:
        log = directory / 'launcher.stderr.log'
        detail = ''
        if log.is_file():
            with log.open('rb') as stream:
                stream.seek(max(0, log.stat().st_size - 2048))
                detail = stream.read().decode(errors='replace')
        raise ValueError('{}; launcher exit {}; logs in {}; {}'.format(
            error, record.get('launcher_exit_status'), directory, detail)) from error
    if getattr(args,'rhi_contracts',False):
        return finish_rhi(args,directory,validation,helpers,record)
    candidate = directory / 'candidate.json'
    evidence = read_json(candidate)
    if helper_digests() != helpers or any(evidence.get(key) != value for key, value in helpers.items()):
        raise ValueError('Renderer helper source changed during supervised execution')
    if sha256(args.app.resolve(strict=True).read_bytes()) != evidence['app_sha256']:
        raise ValueError('Renderer executable changed during supervised execution')
    expected_failure = args.expect_failure
    report = directory / ('failure.json' if expected_failure else 'app.json')
    if sha256(report.read_bytes()) != evidence['app_report_sha256'] or read_json(report) != evidence['app_report']:
        raise ValueError('Renderer report changed during supervised cleanup')
    if expected_failure:
        checks = validate_failure(report, args.backend, args.device, expected_failure, args.expected_revision,
                                  args.expected_arch or platform.machine(), args.expected_dpr, args.expected_qpa, args.background)
    else:
        checks = validate_report(report, args.backend, args.device, args.mode, args.expected_revision,
                                 args.expected_arch or platform.machine(), args.expected_dpr, args.expected_qpa,
                                 args.background, args.scenario)
    if checks != evidence['checks']['expected_failure_ids' if expected_failure else 'executed_smoke_ids']:
        raise ValueError('Renderer checks changed during supervised cleanup')
    if validation_inputs(args) != validation or validate_vulkan_validation(validation, directory) != evidence.get('vulkan_validation'):
        raise ValueError('Vulkan validation evidence changed during supervised cleanup')
    allowed = {report.name, 'candidate.json', 'display.json', 'stdout.log', 'stderr.log', 'launcher.stdout.log',
               'launcher.stderr.log', 'processes.json'}
    for output in evidence['app_report'].get('outputs', []):
        allowed.update((output['image'], output['rgba']))
    if validation:
        allowed.add('vk_layer_settings.txt')
    if args.weston:
        allowed.update(WestonSession.files)
        for name, digest in evidence['wayland_compositor_artifacts'].items():
            if name not in WestonSession.files | {'wayland-input.json', 'wayland-input-ready.json'} or sha256((directory / name).read_bytes()) != digest:
                raise ValueError('Compositor artifact changed during supervised cleanup')
            allowed.add(name)
    if any(path.name not in allowed or not path.is_file() for path in directory.iterdir()):
        raise ValueError('Unreported output after supervised cleanup')
    evidence['process_scope'] = record
    evidence['process_scope_sha256'] = sha256((directory / 'processes.json').read_bytes())
    evidence['process_artifacts_sha256'] = {name: sha256((directory / name).read_bytes())
                                           for name in ('processes.json', 'display.json', 'launcher.stdout.log', 'launcher.stderr.log')}
    candidate.write_text(json.dumps(evidence, indent=2) + '\n')
    candidate.replace(directory / 'checks.json')
    print('R0 renderer {}: PASS ({} checks; all owned descendants reaped); {}'.format(
        'expected failure' if expected_failure else 'checks', len(checks), directory))
    return directory


def run(args):
    weston = getattr(args, "weston", None)
    if weston and (args.backend != "vulkan" or args.expected_qpa != "wayland"):
        raise ValueError("Weston proof requires forced Vulkan and --expected-qpa wayland")
    if weston and args.mode == "widget" and args.scenario == "lifecycle" and not args.weston_input_tool:
        raise ValueError("Wayland lifecycle requires a qualified compositor input seat/tool")
    expected_failure = getattr(args, "expect_failure", None)
    if expected_failure and (expected_failure not in ("render", "readback", "shutdown") or
                             args.mode != "widget" or args.scenario != "standard"):
        raise ValueError("expected failure requires standard widget render, readback or shutdown")
    if args.scenario == "recovery" and args.mode != "offscreen":
        raise ValueError("recovery requires the owned offscreen host")
    if args.scenario == "reparent" and args.mode != "widget":
        raise ValueError("reparent requires the borrowed widget host")
    validation = validation_inputs(args)
    helpers = helper_digests()
    app = args.app.resolve(strict=True)
    args.report_dir.mkdir(parents=True, exist_ok=True)
    worker = getattr(args, '_worker_directory', None)
    if worker:
        directory = worker.resolve(strict=True)
        if worker.is_symlink() or directory.parent != args.report_dir.resolve() or not directory.name.startswith('run-') or {p.name for p in directory.iterdir()} != {'launcher.stdout.log', 'launcher.stderr.log'}:
            raise ValueError('Worker requires the fresh supervisor-owned evidence directory')
        (directory / 'display.json').write_text(json.dumps(capture_display(os.environ), indent=2) + '\n')
    else:
        directory = Path(tempfile.mkdtemp(prefix="run-", dir=args.report_dir))
    report = directory / "app.json"
    binary_digest = sha256(app.read_bytes())
    command = [str(app), "--backend=" + args.backend, "--renderer-report=" + str(report.resolve()),
               "--render-output=" + str((directory / "frame.png").resolve()),
               "--background=" + args.background, "--scenario=" + args.scenario]
    if expected_failure:
        command.append("--inject-failure=" + expected_failure)
    session = WestonSession(directory, weston, args.weston_prefix, args.weston_backend,
                            args.weston_input_tool if args.mode == "widget" and args.scenario == "lifecycle" else None) if weston else None
    try:
        with session if session else contextlib.nullcontext():
            env = None
            if validation:
                env = validation_environment(validation, directory, session.client_env if session else os.environ)
                if session:
                    session.client_env = env
            result = session.execute(command, args.timeout) if session else subprocess.run(command, capture_output=True, timeout=args.timeout, **({'env': env} if env else {}))
            (directory / "stdout.log").write_bytes(result.stdout)
            (directory / "stderr.log").write_bytes(result.stderr)
            validation_result = validate_vulkan_validation(validation, directory)
            if result.returncode != (1 if expected_failure else 0):
                raise ValueError("renderer exited {}: {}; logs in {}".format(
                    result.returncode, result.stderr.decode(errors="replace")[-2000:], directory))
    except subprocess.TimeoutExpired as error:
        for name, output in (("stdout.log", error.stdout), ("stderr.log", error.stderr)):
            if output is not None or not (directory / name).exists():
                (directory / name).write_bytes(output or b"")
        raise ValueError("renderer timed out; logs in " + str(directory)) from error
    if sha256(app.read_bytes()) != binary_digest:
        raise ValueError("executable changed during execution")
    if expected_failure:
        report = directory / "failure.json"
        checks = validate_failure(report, args.backend, args.device, expected_failure, args.expected_revision,
                                  args.expected_arch or platform.machine(), args.expected_dpr, args.expected_qpa,
                                  args.background)
    else:
        checks = validate_report(report, args.backend, args.device, args.mode, args.expected_revision,
                                 args.expected_arch or platform.machine(), args.expected_dpr, args.expected_qpa,
                                 args.background, args.scenario)
    app_report = read_json(report)
    allowed = {report.name, "stdout.log", "stderr.log"}
    if validation:
        allowed.add('vk_layer_settings.txt')
    if worker:
        allowed.update(('display.json', 'launcher.stdout.log', 'launcher.stderr.log'))
    native_input = None
    if args.mode == "widget" and args.scenario == "lifecycle" and app_report.get("runtime", {}).get("qpa") == "wayland":
        native_input = directory / "wayland-input.json"
        validate_input_marker(native_input)
        allowed.add(native_input.name)
    if session:
        allowed.update(session.files)
    for output in app_report.get("outputs", []):
        allowed.update((output["image"], output["rgba"]))
    if any(path.name not in allowed or not path.is_file() for path in directory.iterdir()):
        raise ValueError("unreported output in fresh evidence directory (including possible failed-frame pixels)")
    icds = []
    if args.device == "software":
        selection = os.environ.get("VK_DRIVER_FILES") or os.environ.get("VK_ICD_FILENAMES", "")
        selected = {Path(value).resolve() for value in selection.split(os.pathsep) if value}
        declared = {path.resolve() for path in args.icd_manifest}
        if not declared or selected != declared:
            raise ValueError("software qualification requires exactly the declared ICD manifests to be forced in the loader environment")
    for path in args.icd_manifest:
        icds.append({"manifest": path.name, "sha256": sha256(path.read_bytes())})
    if helper_digests() != helpers:
        raise ValueError("renderer helper source changed during execution")
    evidence = {"schema_version": 3, "evidence_kind": "r0-spike-expected-failure" if expected_failure else "r0-spike-runner",
                "app_sha256": binary_digest,
                "app_report_sha256": sha256(report.read_bytes()), "command": command,
                **helpers,
                "checks": {"executed_smoke_ids": [] if expected_failure else checks, "failed": 0, "skipped": 0,
                           "gtest": None, "scope": "R0 landmarks; not production renderer suites"},
                "software_icds": icds, "app_report": app_report}
    if session:
        evidence["wayland_compositor"] = session.record
        evidence["wayland_compositor_artifacts"] = {name: sha256((directory / name).read_bytes()) for name in sorted(session.files)}
    if native_input:
        evidence["wayland_input_sha256"] = sha256(native_input.read_bytes())
    if validation:
        evidence['vulkan_validation'] = validation_result
    if expected_failure:
        evidence["checks"].update(expected_failure_ids=checks, scope="R0 expected terminal failure; no rendered-success claim")
    (directory / ('candidate.json' if worker else 'checks.json')).write_text(json.dumps(evidence, indent=2) + "\n", encoding="utf-8")
    print("R0 renderer {}: {} ({} checks); {}".format("expected failure" if expected_failure else "checks",
          'candidate awaiting process cleanup' if worker else 'PASS', len(checks), directory))
    return directory


def main():
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    scope = parser.add_mutually_exclusive_group(required=True)
    scope.add_argument("--spike", action="store_true",
                        help="Explicit R0 scope; does not certify the application migration")
    scope.add_argument('--rhi-contracts',action='store_true',help='Provisional R1 source/offscreen GTests, not full R1 acceptance')
    scope.add_argument('--build-contracts',action='store_true',help='Provisional R1 CPU CMake cases plus native GTest inspection')
    scope.add_argument('--production-builds',action='store_true',help='Provisional R1 tests-OFF GUI-less library compilation only')
    scope.add_argument('--library-tests',action='store_true',help='Provisional R1 one Python library profile plus its CPU test baseline; no RHI build')
    scope.add_argument('--host-builds',action='store_true',help='Provisional R1 fresh real UI/CLI source checks; no widget/GPU acceptance')
    scope.add_argument('--installed-widget',action='store_true',help='Check an installed launcher on a real display; records artifact and launcher identities')
    scope.add_argument('--installed-cli',action='store_true',help='Check an installed CLI renderer and record artifact and output identities')
    scope.add_argument('--verify-installed',type=Path,help='Revalidate a retained installed renderer directory')
    parser.add_argument('--package-artifact',type=Path,help='Exact package artifact associated with the installed launcher')
    parser.add_argument('--app-argument',action='append',default=[],help='Argument preceding renderer smoke flags, for a package launcher')
    parser.add_argument('--host-profile',choices=HOST_PROFILES,help='Required explicit host renderer/Python profile')
    parser.add_argument('--host-kind',choices=('both','ui','cli'),help='Real host selection (default both); never an SDK fallback')
    parser.add_argument('--host-no-persistence',action='store_true',help='Explicit persistence OFF; requires --host-kind cli')
    parser.add_argument('--host-install',action='store_true',help='Install, move and loader-audit a native CLI or dual UI-only profile')
    parser.add_argument('--host-bundle',action='store_true',help='Create and exercise a native Mac UI bundle candidate')
    parser.add_argument('--host-appimage',action='store_true',help='Create and exercise a Linux x64 AppImage candidate')
    parser.add_argument('--host-nsis',action='store_true',help='Create and exercise a native Windows NSIS candidate')
    parser.add_argument('--host-snap',action='store_true',help='Create and exercise a Linux x64 Snap candidate')
    parser.add_argument('--host-widget-smoke',action='store_true',help='Render a real document on the selected native RHI widget')
    parser.add_argument('--host-legacy-smoke',action='store_true',help='Check legacy widget cases on a tested dual UI host')
    parser.add_argument('--host-cli-smoke',action='store_true',help='Render a real script through the native RHI CLI')
    parser.add_argument('--host-tests',choices=('ON','OFF'),help='Host unit-test selection (default ON); OFF forbids GTest discovery')
    parser.add_argument('--host-cairo',action='store_true',help='Also require the installed Cairo provider and its host test')
    parser.add_argument('--platform',choices=sorted(inventory.CASE_PLATFORMS),help='Exact native platform for production/host builds')
    parser.add_argument('--build-source',action='store_true',help='With --rhi-contracts, build fresh GUI-less source and run all CPU tests first')
    parser.add_argument('--library-matrix',action='store_true',help='With --build-source, also build/test fresh CPU, legacy and dual libraries; not host/pixel acceptance')
    parser.add_argument('--library-group',choices=('all','core','python'),default='all',
        help='Required CI partitions cover the full matrix; Python tests repeat the CPU baseline')
    parser.add_argument('--library-profile',choices=('cpu-python','legacy-python','dual-python','rhi-python'),
        help='Select one Python-enabled profile; with --library-tests no RHI target is built')
    parser.add_argument('--configuration',help='Exact manifest configuration ID for R1; no hand-picked case subsets')
    parser.add_argument('--r4-canvas',action='store_true',help='Run only the reviewed R4 source canvas cases on native hardware/software')
    parser.add_argument('--r4-cli',action='store_true',help='Run the reviewed R4 source CLI cases on native hardware/software')
    parser.add_argument('--r4-legacy',action='store_true',help='Run the R4 legacy compatibility widget cases')
    parser.add_argument('--r3-assets','--r3-text',dest='r3_text',action='store_true',help='Run the R3 native text and image contracts')
    parser.add_argument('--build-dir',type=Path,help='R1 CMake build containing the tested offline shader packages')
    parser.add_argument('--provider-prefix',type=Path,help='Required actual Qt/qsb provider boundary for R1')
    parser.add_argument("--app", type=Path)
    parser.add_argument("--backend", choices=("vulkan", "metal", "legacy-opengl"))
    parser.add_argument("--device", choices=("software", "hardware", "virtual", "any"))
    parser.add_argument("--mode", choices=("offscreen", "widget"))
    parser.add_argument('--cmake',type=Path,help='Build-contract CMake executable; defaults to PATH')
    parser.add_argument('--generator',help='Build-contract CMake generator, including multi-config generators')
    parser.add_argument('--trace-format',choices=('auto','json-v1','human'),default='auto',help='Build trace adapter; auto preserves the CPU CMake 3.15 floor')
    parser.add_argument('--cmake-option',action='append',default=[],help='Non-fixture SDK KEY=VALUE, applied to fresh build cases')
    parser.add_argument('--case-cmake-option',action='append',default=[],help='VARIANT:KEY=VALUE SDK override, e.g. matched per-case toolchains')
    parser.add_argument("--report-dir", type=Path, required=True)
    parser.add_argument("--timeout", type=float, default=30)
    parser.add_argument("--expected-revision")
    parser.add_argument("--expected-arch")
    parser.add_argument("--expected-dpr", type=float)
    parser.add_argument("--expected-qpa")
    parser.add_argument("--background", choices=("opaque", "transparent"), default="opaque")
    parser.add_argument("--scenario", choices=("standard", "lifecycle", "recovery", "reparent"), default="standard")
    parser.add_argument("--expect-failure", choices=("render", "readback", "shutdown"),
                        help="Require exact standard-widget terminal failure, not rendered-success evidence")
    parser.add_argument("--icd-manifest", type=Path, action="append", default=[])
    parser.add_argument('--vulkan-validation-manifest', type=Path, help='Require Linux core/synchronization validation and actual loaded-layer proof')
    parser.add_argument('--vulkan-validation-library', type=Path, help='Exact prebuilt Khronos validation .so paired with the manifest')
    parser.add_argument("--weston", type=Path, help="Isolated qualified Weston 14 session; not an app backend fallback")
    parser.add_argument("--weston-prefix", type=Path, help="Extracted/system provider prefix (default: executable prefix)")
    parser.add_argument("--weston-backend", choices=("headless", "x11"), default="headless")
    parser.add_argument("--weston-input-tool", type=Path, help="Qualified xdotool F12; lifecycle only, targeted to Weston on Xvfb")
    parser.add_argument('--xvfb-run', type=Path, help='Own an isolated Xvfb process tree; accept results only after reaping every descendant')
    parser.add_argument('--_worker-directory', type=Path, help=argparse.SUPPRESS)
    args = parser.parse_args()
    if sum((args.r4_cli,args.r4_canvas,args.r4_legacy,args.r3_text))>1: parser.error('Select one renderer suite')
    if args.r3_text and not args.rhi_contracts:
        parser.error('--r3-assets requires --rhi-contracts')
    if args.r4_legacy and (not args.rhi_contracts or args.build_source or args.build_contracts or
                           args.production_builds or args.host_builds or args.library_tests or not args.build_dir or
                           not args.configuration or not args.app or not args.expected_qpa):
        parser.error('--r4-legacy requires an existing native widget build and configuration')
    if (args.r4_canvas or args.r4_cli) and not args.rhi_contracts:
        parser.error('--r4-canvas/--r4-cli require --rhi-contracts')
    if args.r4_canvas and args.build_source:
        parser.error('--r4-canvas requires an existing matching UI build')
    if args.device == 'virtual' and not args.rhi_contracts:
        parser.error('verified virtual Metal is only authorized for R1 --rhi-contracts')
    if args.build_source and not args.rhi_contracts:parser.error('--build-source requires --rhi-contracts')
    if args.library_matrix and not args.build_source:parser.error('--library-matrix requires --build-source')
    if args.library_group!='all' and not (args.library_matrix or args.production_builds or args.library_tests):
        parser.error('--library-group requires a library build scope')
    if args.library_profile is not None and not (args.library_matrix or args.library_tests):
        parser.error('--library-profile requires --library-matrix or --library-tests')
    if args.library_tests:
        if not args.platform:parser.error('--library-tests requires --platform')
        if args.library_group!='python' or args.library_profile is None:
            parser.error('--library-tests requires --library-group python and one --library-profile')
        if args.generator is None:parser.error('--library-tests requires an explicit native build generator')
        if args.trace_format!='auto':parser.error('--library-tests does not accept a build trace format')
    if args.host_builds:
        if not args.host_profile:parser.error('--host-builds requires --host-profile')
        if args.host_kind is None:args.host_kind='both'
        if args.host_no_persistence and args.host_kind!='cli':parser.error('--host-no-persistence requires --host-kind cli')
        if args.host_install and (args.host_kind=='both' or (args.host_kind=='ui' and not host_uses_rhi(args.host_profile))):
            parser.error('--host-install requires a CLI-only or RHI UI-only profile')
        if args.host_bundle and (not args.host_install or args.host_kind!='ui' or
                                 not (args.platform or '').startswith('MAC-')):
            parser.error('--host-bundle requires an installed native Mac UI profile')
        if args.host_appimage and (not args.host_install or args.host_kind!='ui' or args.platform!='LINUX-X64'):
            parser.error('--host-appimage requires an installed Linux x64 UI profile')
        if args.host_nsis and (not args.host_install or args.host_kind!='ui' or args.platform!='WIN-X64'):
            parser.error('--host-nsis requires an installed Windows UI profile')
        if args.host_snap and (not args.host_install or args.host_kind!='ui' or args.platform!='LINUX-X64'):
            parser.error('--host-snap requires an installed Linux x64 UI profile')
        if args.host_tests is None:args.host_tests='ON'
        if args.host_widget_smoke and (args.host_kind=='cli' or not host_uses_rhi(args.host_profile)):
            parser.error('--host-widget-smoke requires an RHI UI host')
        if args.host_legacy_smoke and (args.host_kind!='ui' or not args.host_profile.startswith('dual') or args.host_tests!='ON'):
            parser.error('--host-legacy-smoke requires a tested dual UI-only host')
        if args.host_cli_smoke and (args.host_kind=='ui' or not host_uses_rhi(args.host_profile)):
            parser.error('--host-cli-smoke requires an RHI CLI host')
    elif args.host_profile or args.host_tests or args.host_cairo or args.host_kind or args.host_no_persistence or args.host_install or args.host_bundle or args.host_appimage or args.host_nsis or args.host_snap or args.host_widget_smoke or args.host_cli_smoke or args.host_legacy_smoke:
        parser.error('Host profile/test/Cairo arguments require --host-builds')
    if args.production_builds or args.host_builds or args.library_tests:
        if not args.platform:parser.error('Production/host builds require --platform')
        if any(getattr(args,k) for k in ('backend','device','mode','provider_prefix','expected_qpa','xvfb_run',
                'weston','weston_prefix','weston_input_tool','vulkan_validation_manifest','vulkan_validation_library',
                'icd_manifest','expected_revision','expected_arch','expected_dpr','expect_failure')) or (
                args.trace_format!='auto' or args.scenario!='standard' or args.background!='opaque'):
            parser.error('Production compilation cannot substitute for graphics/runtime checks')
    elif args.verify_installed:
        if not args.platform or not args.package_artifact or not args.expected_revision:
            parser.error('--verify-installed requires platform, artifact and revision')
        if any(getattr(args,k) for k in ('app','app_argument','device','backend','mode','build_source','expected_qpa','cmake',
                'generator','cmake_option','case_cmake_option','host_builds','xvfb_run','weston','build_dir',
                'configuration','library_matrix','r4_canvas','r4_cli','r4_legacy','r3_text')):
            parser.error('Verification cannot execute a launcher or build')
    elif args.installed_widget or args.installed_cli:
        if not args.platform or not args.app or not args.device or not args.expected_qpa or not args.expected_revision:
            parser.error('--installed-widget requires platform, app, device, expected QPA and revision')
        if any(getattr(args,k) for k in ('backend','mode','provider_prefix','xvfb_run','weston','build_source',
                'host_profile','host_kind','host_install','host_widget_smoke','host_cli_smoke','host_legacy_smoke',
                'host_no_persistence','host_cairo','host_tests','expected_arch','expected_dpr','expect_failure',
                'vulkan_validation_manifest','vulkan_validation_library','icd_manifest','cmake','generator',
                'cmake_option','case_cmake_option')):
            parser.error('Installed widget checks cannot use source or other graphics options')
    elif args.platform:parser.error('--platform requires a native production, host, library or installed scope')
    if not (args.build_contracts or args.production_builds or args.host_builds or args.library_tests or args.installed_widget or args.installed_cli or args.verify_installed):
        for name in ('app','backend','device','mode'):
            if name=='app' and args.build_source:continue
            if getattr(args,name) is None:parser.error('--'+name+' is required for graphics checks')
        if (((args.cmake or args.generator or args.cmake_option) and not args.build_source) or
                (args.case_cmake_option and not args.library_matrix) or args.trace_format!='auto'):
            parser.error('CMake build arguments require --build-contracts')
    if not 0 < args.timeout <= 300:
        parser.error("timeout must be in (0, 300]")
    if not (args.installed_widget or args.installed_cli or args.verify_installed) and (args.package_artifact or args.app_argument):
        parser.error('Package arguments require --installed-widget or --installed-cli')
    if args.xvfb_run and args._worker_directory:
        parser.error('A supervised worker cannot recursively launch another display')
    try:
        if args.verify_installed:
            verify_installed_renderer(args.verify_installed,args.package_artifact,args.expected_revision,args.platform)
            print('Installed renderer evidence: PASS')
            return
        if args.installed_widget:
            installed_widget_check(args)
            return
        if args.installed_cli:
            installed_renderer_check(args,False)
            return
        if args.r4_legacy:
            run_legacy_contracts(args)
            return
        if args.host_builds:
            build_host_source(args)
            return
        if args.production_builds:
            build_production_libraries(args)
            return
        if args.library_tests:
            build_library_tests(args)
            return
        if args.build_contracts:
            run_build_contracts(args)
            return
        argv=sys.argv[1:]
        if args.build_source:
            build_rhi_source(args)
            # The Linux worker executes this binary, never a recursive build.
            argv=source_worker_argv(argv,args)
        if args.rhi_contracts:
            rhi_selection(args) # Fail tuple/scope mistakes before launching a display or device.
        run_isolated(args, argv) if args.xvfb_run else run_rhi(args) if args.rhi_contracts else run(args)
    except (OSError, ValueError, TypeError, KeyError, subprocess.SubprocessError, zlib.error) as error:
        parser.exit(1, "{} renderer checks: FAIL: {}\n".format('installed' if args.installed_widget or args.installed_cli else 'R1' if args.rhi_contracts or args.build_contracts or args.production_builds or args.host_builds else 'R0',error))


if __name__ == "__main__":
    main()
