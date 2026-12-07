#!/usr/bin/env python3
"""Overlay ONLY a fresh unbuilt projects/omp_vision from install-firmware.py."""
from pathlib import Path
import argparse
import shutil
import subprocess

HERE = Path(__file__).resolve().parent

def replace(path, before, after):
    text = path.read_text()
    if text.count(before) != 1:
        raise SystemExit(f'Unexpected pinned source: {path.name}: {before!r}')
    path.write_text(text.replace(before, after))

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('project', type=Path)
    p = parser.parse_args().project.resolve()
    ws = p.parent.parent
    if (p.name != 'omp_vision' or p.parent.name != 'projects' or not (p/'.hello-template').is_dir()
            or any((p/f).exists() for f in ('build', 'sdkconfig', 'components/esp_iris'))):
        raise SystemExit('Expected fresh, unbuilt, isolated projects/omp_vision reply overlay')
    u, b = (ws/'submodule'/d for d in ('esp-mosaico-utils', 'esp-mosaico-bsp'))
    for repo, pin in [(u,'be151ae047014e79a9c7ae0092dd203844499003'),(b,'5f88b91e1be055d1d3674364123b2779a1758377')]:
        if subprocess.check_output(['git','-C',repo,'rev-parse','HEAD'],text=True).strip() != pin:
            raise SystemExit('Unexpected dependency revision')
    a = p/'components/app_reply'
    iris = p/'components/esp_iris'
    shutil.copytree(u/'ESP-Iris/components/esp_iris', iris,
                    ignore=shutil.ignore_patterns('tools','examples','test_apps','agent','__pycache__'))
    # Source patch applies only to this copy, never the shared stack. Keep both named CDCs intact.
    subprocess.run(['patch','-p1','-i',HERE/'firmware/iris-usb.patch'],cwd=iris,check=True)
    for package in ('iris_usb_flash','iris_gateway'):
        shutil.copytree(u/'ESP-Iris/components/esp_iris/tools'/package, iris/'tools'/package,
                        ignore=shutil.ignore_patterns('__pycache__'))
    replace(p/'main/idf_component.yml', '../../../submodule/esp-mosaico-utils/ESP-Iris/components/esp_iris', '../components/esp_iris')
    private_bsp = p/'.camera-bsp'
    camera = private_bsp/'components/mosaico_module_camera'
    shutil.copytree(b/'components/mosaico_module_camera', camera)
    for dep in ('esp-mosaico-bsp', 'mosaico_module_mgr'):
        (camera.parent/dep).symlink_to(b/'components'/dep, target_is_directory=True)
    subprocess.run(['patch','-p1','-i',HERE/'firmware/camera-pwdn.patch'], cwd=private_bsp, check=True)
    with (p/'main/idf_component.yml').open('a') as f:
        f.write('  mosaico_module_camera:\n    path: "../.camera-bsp/components/mosaico_module_camera"\n')
    for name in ['private_camera.c','private_camera.h','private_main.c']:
        shutil.copyfile(HERE/'firmware'/name, a/'device'/name)
    replace(a/'CMakeLists.txt','"device/main.c"','"device/private_main.c" "device/private_camera.c"')
    replace(a/'CMakeLists.txt','PRIV_REQUIRES esp-mosaico-bsp', 'PRIV_REQUIRES mosaico_module_camera esp_tinyusb esp-mosaico-bsp')
    (a/'Kconfig').write_text('config OMP_PRIVATE_CAMERA\n    bool\n    default y\n')
    shutil.copyfile(HERE/'firmware/dependencies.lock', p/'dependencies.lock')
    if (p/'.private-idf').is_symlink():
        raise SystemExit('Private SDK must be a real copy, not a symlink')
    # Explicitly fence the upstream camera CMake that can patch $IDF_PATH.
    replace(p/'CMakeLists.txt','cmake_minimum_required(VERSION 3.16)', '''cmake_minimum_required(VERSION 3.16)
get_filename_component(private_idf "${CMAKE_CURRENT_LIST_DIR}/.private-idf" REALPATH)
get_filename_component(active_idf "$ENV{IDF_PATH}" REALPATH)
if(IS_SYMLINK "${CMAKE_CURRENT_LIST_DIR}/.private-idf" OR NOT "${private_idf}" STREQUAL "${active_idf}" OR NOT EXISTS "${private_idf}/tools/idf.py")
    message(FATAL_ERROR "Vision build requires a separate .private-idf SDK copy. Never build against shared IDF.")
endif()''')
    replace(p/'sdkconfig.defaults','CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH=y','CONFIG_ESP_COREDUMP_ENABLE_TO_NONE=y')
    replace(p/'sdkconfig.defaults','CONFIG_ESP_IRIS_TRANSPORT_TCP=y','# CONFIG_ESP_IRIS_TRANSPORT_TCP is not set')
    replace(p/'sdkconfig.defaults','CONFIG_COMPILER_OPTIMIZATION_PERF=y','CONFIG_COMPILER_OPTIMIZATION_SIZE=y')
    with (p/'sdkconfig.application.defaults').open('a') as f:
        f.write('\n# Private camera variant only\nCONFIG_TINYUSB_VENDOR_COUNT=1\nCONFIG_TINYUSB_VENDOR_TX_BUFSIZE=2048\nCONFIG_TINYUSB_VENDOR_RX_BUFSIZE=512\nCONFIG_TINYUSB_VENDOR_EPSIZE=512\n# CONFIG_USJ_ENABLE_USB_SERIAL_JTAG is not set\nCONFIG_MOSAICO_MODULE_CAMERA=y\nCONFIG_CAMERA_OV3640_DVP_DEFAULT_FMT_YUV422_UYVY_1024X768_25FPS=y\nCONFIG_CAMERA_SC101IOT_DVP_YUV422_640X480_15FPS=y\nCONFIG_CAMERA_SC101IOT_DVP_DEFAULT_FMT_YUV422_640X480_15FPS=y\n')
    print(f'Prepared {p}; no device operations.')

if __name__ == '__main__':
    main()
