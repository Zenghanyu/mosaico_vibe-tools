#!/usr/bin/env python3
"""Overlay a fresh pinned Hello World project; no network, build or device I/O."""
import argparse
from pathlib import Path
import re
import shutil
import subprocess

UTILS = 'be151ae047014e79a9c7ae0092dd203844499003'
BSP = '5f88b91e1be055d1d3674364123b2779a1758377'
FIRMWARE = Path(__file__).resolve().parents[1] / 'firmware'


def require(cond, msg):
    if not cond:
        raise SystemExit(msg)


def pinned(repo, expected):
    sha = subprocess.check_output(['git', '-C', str(repo), 'rev-parse', 'HEAD'], text=True).strip()
    require(sha == expected, f'Expected {repo.name} at {expected}; found {sha}')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('project', type=Path, help='workspace/projects/<fresh-project>')
    proj = parser.parse_args().project.resolve()
    ws = proj.parent.parent
    require(proj.parent.name == 'projects' and (ws / '.mosaico.json').is_file(), 'Expected workspace/projects/<name>')
    utils = ws / 'submodule/esp-mosaico-utils'
    bsp = ws / 'submodule/esp-mosaico-bsp'
    pinned(utils, UTILS)
    pinned(bsp, BSP)
    seed = utils / 'mosaico-tools/templates/hello_world'
    root = proj / 'CMakeLists.txt'
    manifest = proj / 'main/idf_component.yml'
    cmake = root.read_text()
    deps = manifest.read_text()
    application = proj / 'sdkconfig.application.defaults'
    defaults = application.read_text()
    keep = proj / '.hello-template'
    dest = proj / 'components/app_reply'
    require(not any(p.exists() for p in [keep, dest, proj/'build', proj/'sdkconfig']),
            'Fresh unbuilt project required; will not overwrite an installed overlay or cached config')
    require((proj/'partitions.csv').read_bytes() == (seed/'partitions.csv').read_bytes(), 'Not the pinned partition layout')
    require((proj/'main/CMakeLists.txt').read_bytes() == (seed/'main/CMakeLists.txt').read_bytes(), 'Not Hello World main')
    expected = (seed/'CMakeLists.txt').read_text().splitlines()
    actual = cmake.splitlines()
    def stable(lines):
        return [line for line in lines if not line.startswith(('set(MOSAICO_UTILS_ROOT ', 'set(MOSAICO_BSP_ROOT ', 'project('))]
    require(stable(expected) == stable(actual), 'Unexpected template CMake: refusing to change it')
    require(set(p.name for p in (proj/'components').iterdir()) == {'app_hello', 'app_display'}, 'Unexpected application components')
    require('  espressif/esp-gsp: "==1.5.1"\n' in deps and '  lvgl/lvgl: "==9.5.0"' in deps, 'Unexpected dependency manifest')
    require('CONFIG_LV_FONT_SOURCE_HAN_SANS_SC_16_CJK' not in defaults, 'Unexpected application defaults')
    # Keep original project identity, retained bootloader/recovery, ESP-Iris,
    # USB ownership and system-update build target. Only replace the renderer.
    cmake = re.sub(r'^include\(".*?/cmake/gsp_compiler\.cmake"\)\n', '', cmake, flags=re.M)
    cmake = re.sub(r'(esp_mosaico_app_recovery")\n.*?esp_mosaico_gsp_iris"\)', r'\1)', cmake, flags=re.S)
    cmake += '''
# Check the deployed board's activation ceiling before building a bundle.
add_custom_target(reply-image-budget ALL
    COMMAND "${CMAKE_COMMAND}" "-DIMAGE=${CMAKE_BINARY_DIR}/${PROJECT_NAME}.bin"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/components/app_reply/check-image.cmake"
    DEPENDS app VERBATIM)
add_dependencies(system-update-bundle reply-image-budget)
'''
    keep.mkdir()
    for name in ('app_display', 'app_hello'):
        (proj/'components'/name).rename(keep/name)
    for path in (root, manifest, proj/'main/CMakeLists.txt', application):
        backup = keep/path.relative_to(proj)
        backup.parent.mkdir(exist_ok=True, parents=True)
        shutil.copyfile(path, backup)
    (proj/'main/main.c').rename(keep/'main/main.c')
    dest.mkdir()
    for name in ('CMakeLists.txt', 'reply.h', 'reply.c', 'wire.c', 'check-image.cmake'):
        shutil.copyfile(FIRMWARE/name, dest/name)
    shutil.copytree(FIRMWARE/'device', dest/'device')
    root.write_text(cmake)
    # Match the pinned Interaction driver's strip version, without pulling
    # in its input/IR drivers or the unrelated camera component.
    manifest.write_text(deps.replace('  espressif/esp-gsp: "==1.5.1"\n',
                                     '  espressif/esp_codec_dev: "~1.6"\n'
                                     '  espressif/led_strip: "==3.0.3"\n'
                                     '  mosaico_module_mgr:\n'
                                     '    path: "../../../submodule/esp-mosaico-bsp/components/mosaico_module_mgr"\n'))
    (proj/'main/CMakeLists.txt').write_text('idf_component_register(PRIV_REQUIRES app_reply)\n')
    application.write_text(defaults.rstrip() + '\n' + (FIRMWARE/'reply.defaults').read_text())
    print(f'Installed device sources into {dest}; partition table unchanged.')


if __name__ == '__main__':
    main()
