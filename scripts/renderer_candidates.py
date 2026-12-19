"""Build and smoke native package candidates. These receipts do not grant release acceptance."""

import os
import shutil
import sys
from pathlib import Path

from renderer_evidence import installed_file_digest, validate_widget_smoke
from validate_renderer_inventory import read_json, sha256


class PackageCandidates:
    def __init__(self, directory, prefix, build, platform, flags, environment, step, verify_build):
        self.directory, self.prefix, self.build = directory, prefix, build
        self.platform, self.flags, self.environment = platform, flags, environment
        self.step, self.verify_build = step, verify_build
        self.python = flags['WITH_PYTHONSCRIPT']

    def widget(self, launcher, name, device, qpa, environment, wrapper=()):
        report, image = self.directory / (name + '-widget.json'), self.directory / (name + '-widget.png')
        api = 'metal' if self.platform.startswith('MAC-') else 'vulkan'
        command = launcher if isinstance(launcher, list) else [str(launcher)]
        self.step([*wrapper, *command, '--renderer=' + api, '--render-smoke=widget',
                   '--renderer-report=' + str(report), '--render-output=' + str(image)],
                  name + '-widget', environment=environment)
        evidence = validate_widget_smoke(report, image, self.platform, device)
        data = read_json(report)
        if data.get('qpa') != qpa or any(data.get(key) is not True for key in ('exposed', 'submitted', 'recreated')):
            raise ValueError('Missing package presentation evidence: ' + name)
        self.verify_build(data['build'], self.flags)
        return evidence

    def python_smoke(self, launcher, name, environment, wrapper=()):
        command = launcher if isinstance(launcher, list) else [str(launcher)]
        where = self.step([*wrapper, *command, '--python-smoke'], name + '-python',
                          0 if self.python else 2, environment)
        output, errors = (where / 'stdout.log').read_bytes(), (where / 'stderr.log').read_bytes()
        if ((self.python and b'Python runtime smoke passed:' not in output) or
                (not self.python and b'Python runtime smoke is unavailable' not in errors)):
            raise ValueError('Missing Python runtime smoke evidence: ' + name)
        return dict(enabled=self.python, stdout_sha256=sha256(output), stderr_sha256=sha256(errors))

    def clean(self, prefixes):
        return {k: v for k, v in self.environment.items() if not k.startswith(prefixes)}

    def unix_wrapper(self):
        xvfb = shutil.which('xvfb-run')
        if not xvfb:
            raise ValueError('Package qualification requires xvfb-run')
        return (xvfb, '-a')

    def mac_bundle(self, repo):
        if sys.platform != 'darwin':
            raise ValueError('Bundle qualification requires native macOS')
        bundle = self.directory / 'LibreCAD.app'
        env = self.clean(('DYLD_', 'LD_'))
        env.update(LIBRECAD_BUNDLE_PYTHON='ON' if self.python else 'OFF', PYTHON_EXECUTABLE=sys.executable)
        # Qt deployment can copy libraries whose @rpath dependencies resolve
        # only in the selected platform provider, e.g. Homebrew Brotli.
        provider = Path(os.environ['R1_MAC_PREFIX']) / 'lib'
        if not provider.is_dir():
            raise ValueError('Selected macOS provider library directory is missing')
        env['LIBRECAD_BUNDLE_LIBRARY_DIR'] = str(provider.resolve())
        if os.environ.get('QT_ROOT_DIR'):
            qt_bin = Path(os.environ['QT_ROOT_DIR']) / 'bin'
            env.update(MACDEPLOYQT=str(qt_bin / 'macdeployqt'), QTPATHS=str(qt_bin / 'qtpaths'))
        self.step([str(repo / 'scripts/macos-install/createBundle.sh'), str(self.prefix), str(bundle)],
                  'bundle-create', environment=env)
        self.step(['/usr/bin/codesign', '--verify', '--deep', '--strict', str(bundle)], 'bundle-signature')
        archive, unpacked = self.directory / 'LibreCAD.zip', self.directory / 'unpacked'
        self.step(['/usr/bin/ditto', '-c', '-k', '--keepParent', str(bundle), str(archive)], 'bundle-archive')
        self.step(['/usr/bin/ditto', '-x', '-k', str(archive), str(unpacked)], 'bundle-extract')
        app = unpacked / 'LibreCAD.app'
        self.step(['/usr/bin/codesign', '--verify', '--deep', '--strict', str(app)], 'bundle-extracted-signature')
        env = self.clean(('DYLD_', 'QT_', 'PYTHON'))
        env.update(QT_QPA_PLATFORM='cocoa', LIBRECAD_REQUIRE_BUNDLED_PYTHON='1',
                   PYTHONHOME='/__librecad_python_poison__', PYTHONPATH='/__librecad_python_poison__')
        launcher = app / 'Contents/MacOS/librecad'
        # Virtual Metal is allowed for source CI only after native identity validation.
        # The smoke helper needs the observed device class before validating its pixels.
        return self.bundle_smoke(launcher, archive, env)

    def bundle_smoke(self, launcher, archive, env):
        report, image = self.directory / 'bundle-widget.json', self.directory / 'bundle-widget.png'
        self.step([str(launcher), '--renderer=metal', '--render-smoke=widget',
                   '--renderer-report=' + str(report), '--render-output=' + str(image)],
                  'bundle-widget', environment=env)
        device = read_json(report)['device']['device']
        if device not in ('hardware', 'virtual'):
            raise ValueError('Unexpected bundle Metal device')
        evidence = validate_widget_smoke(report, image, self.platform, device)
        data = read_json(report)
        if data.get('qpa') != 'cocoa' or any(data.get(k) is not True for k in ('exposed', 'submitted', 'recreated')):
            raise ValueError('Missing bundle presentation evidence')
        self.verify_build(data['build'], self.flags)
        return dict(archive_sha256=installed_file_digest(archive), launcher_sha256=installed_file_digest(launcher),
                    render=evidence, python=self.python_smoke(launcher, 'bundle', env), accepted=False)

    def appimage(self, repo, revision):
        if self.platform != 'LINUX-X64':
            raise ValueError('AppImage qualification requires native Linux x64')
        package = self.directory / 'appimage'
        self.step([str(repo / 'scripts/ubuntu-install/createRendererAppImage.sh'),
                   str(self.prefix), str(package), revision], 'appimage-create')
        images = list(package.glob('*.AppImage'))
        if len(images) != 1:
            raise ValueError('Expected one renderer AppImage')
        env = self.clean(('LD_', 'QT_', 'PYTHON'))
        env.update(QT_QPA_PLATFORM='xcb', APPIMAGE_EXTRACT_AND_RUN='1', LIBRECAD_REQUIRE_BUNDLED_PYTHON='1',
                   PYTHONHOME='/__librecad_python_poison__', PYTHONPATH='/__librecad_python_poison__',
                   VK_DRIVER_FILES=os.environ['VK_DRIVER_FILES'])
        evidence = self.widget(images[0], 'appimage', 'software', 'xcb', env, self.unix_wrapper())
        python = self.python_smoke(images[0], 'appimage', env, self.unix_wrapper())
        return dict(artifact_sha256=installed_file_digest(images[0]), render=evidence, python=python, accepted=False)

    def snap(self, repo):
        if self.platform != 'LINUX-X64':
            raise ValueError('Snap qualification requires native Linux x64')
        project = self.directory / 'snap-project'
        self.step([str(repo / 'scripts/ubuntu-install/createRendererSnap.sh'), str(self.prefix), str(project)],
                  'snap-create')
        snaps = list(project.glob('*.snap'))
        if len(snaps) != 1:
            raise ValueError('Expected one renderer Snap')
        name = 'librecad-renderer-ci'
        launcher = Path('/snap/bin') / name
        if launcher.exists():
            raise ValueError('Renderer Snap already installed')
        sudo, snap = shutil.which('sudo'), shutil.which('snap')
        if not sudo or not snap:
            raise ValueError('Snap qualification requires sudo and snap')
        self.step([sudo, snap, 'install', '--dangerous', '--devmode', str(snaps[0])], 'snap-install')
        try:
            env = self.clean(('LD_', 'QT_', 'PYTHON', 'VK_'))
            env.update(QT_QPA_PLATFORM='xcb', PYTHONHOME='/__librecad_python_poison__',
                       PYTHONPATH='/__librecad_python_poison__')
            # snap dispatches by argv; resolving the /snap/bin symlink loses the app name.
            command = [snap, 'run', name]
            evidence = self.widget(command, 'snap', 'software', 'xcb', env, self.unix_wrapper())
            python = self.python_smoke(command, 'snap', env, self.unix_wrapper())
            return dict(artifact_sha256=installed_file_digest(snaps[0]), render=evidence, python=python, accepted=False)
        finally:
            self.step([sudo, snap, 'remove', '--purge', name], 'snap-remove')

    def nsis(self):
        if sys.platform != 'win32':
            raise ValueError('NSIS qualification requires native Windows')
        cpack = shutil.which('cpack')
        if not cpack or not shutil.which('makensis'):
            raise ValueError('NSIS qualification requires CPack and makensis')
        packages = self.directory / 'nsis'
        packages.mkdir()
        self.step([cpack, '--config', str(self.build / 'CPackConfig.cmake'), '-C', 'Release',
                   '-G', 'NSIS', '-B', str(packages)], 'nsis-create')
        installers = list(packages.glob('*.exe'))
        if len(installers) != 1:
            raise ValueError('Expected one NSIS installer')
        installer = installers[0]
        installed = self.directory / 'LibreCAD installed Ω'
        # NSIS requires an unquoted final /D argument, even when it contains spaces.
        # The child inherits the runner's Windows Job for bounded cleanup.
        invoke = ('import subprocess,sys; '
                  'subprocess.run(\'"\' + sys.argv[1] + \'" /S /D=\' + sys.argv[2], '
                  'executable=sys.argv[1],check=True)')
        self.step([sys.executable, '-B', '-c', invoke, str(installer), str(installed)], 'nsis-install')
        launcher = installed / 'bin/librecad.exe'
        if not launcher.is_file():
            raise ValueError('NSIS launcher missing')
        env = self.clean(('QT_', 'PYTHON', 'LC_RENDERER_'))
        system = Path(os.environ['SystemRoot'])
        # Keep only the pinned Vulkan loader and ICD alongside Windows system
        # tools. The installed application must not depend on the build PATH.
        manifest = Path(os.environ['VK_DRIVER_FILES']).resolve(strict=True)
        loader = manifest.parent / 'vulkan-1.dll'
        if not loader.is_file():
            raise ValueError('Pinned Vulkan loader missing for NSIS smoke')
        env.update(PATH=os.pathsep.join((str(manifest.parent), str(system / 'System32'), str(system))),
                   VK_DRIVER_FILES=str(manifest), QT_QPA_PLATFORM='windows',
                   LIBRECAD_REQUIRE_BUNDLED_PYTHON='1', LIBRECAD_REQUIRE_PYTHON_EXTENSION_CLOSURE='1',
                   PYTHONHOME='C:/__librecad_python_poison__',
                   PYTHONPATH='C:/__librecad_python_poison__')
        evidence = self.widget(launcher, 'nsis', 'software', 'windows', env)
        return dict(artifact_sha256=installed_file_digest(installer), launcher_sha256=installed_file_digest(launcher),
                    render=evidence, python=self.python_smoke(launcher, 'nsis', env), accepted=False)
