project('w810i', 'c', version: '0.1.0', meson_version: '>=1.3.0',
        default_options: ['c_std=gnu11', 'buildtype=release', 'warning_level=2', 'default_library=static'])

windows = host_machine.system() == 'windows'
root = meson.project_source_root().replace('\\', '/')
work = get_option('work')
distro = get_option('distro')

# Собираются статически: рядом с программой не нужны чужие библиотеки
lh_options = import('cmake').subproject_options()
lh_options.add_cmake_defines({
    'CMAKE_BUILD_TYPE': 'Release', 'LH_BUILD_TESTS': false, 'LH_BUILD_DOCS': false, 'LH_BUILD_BENCH': false,
    'LH_LIBRARY_OPTION_OS': true, 'LH_LIBRARY_OPTION_OS_WINDOW': true, 'LH_LIBRARY_OPTION_LTO': 'OFF',
})
lh_options.set_override_option('warning_level', '0')
lh = import('cmake').subproject('lh', options: lh_options).dependency('lh')
math = meson.get_compiler('c').find_library('m', required: false)

core = static_library('w810i',
    'src/w810i/disks.c', 'src/w810i/emulator.c', 'src/w810i/firmware.c', 'src/w810i/host.c',
    'src/w810i/json.c', 'src/w810i/keys.c', 'src/w810i/mbn.c', 'src/w810i/message.c', 'src/w810i/proc.c', 'src/w810i/touch.c',
    include_directories: 'include', dependencies: lh,
    c_args: ['-DW810_FILES="' + root + '"', '-DW810_WORK="' + work + '"', '-DW810_DISTRO="' + distro + '"'])
core_dep = declare_dependency(link_with: core, include_directories: 'include', dependencies: [lh, math],
    link_args: windows ? ['-static'] : [])

window = ['src/main.c', 'src/w810i/canvas.c', 'src/w810i/keyboard.c', 'src/w810i/text.c']
res = []
if windows # значок файла .exe; пути и ключи в UTF-8, размеры в точках монитора
    window += import('windows').compile_resources('res/icon.rc', depend_files: ['res/icon.ico', 'res/app.manifest'])
    res += import('windows').compile_resources('res/console.rc', depend_files: 'res/app.manifest')
endif
executable('w810phone', window, dependencies: core_dep, win_subsystem: 'windows')
fw = executable('w810fw', 'src/w810fw.c', res, dependencies: core_dep)
subdir('assets')

test('phone', executable('test_phone', 'test/test_phone.c', res, dependencies: core_dep))

# meson compile -C build qemu    — собрать эмулятор
# meson compile -C build phone   — собрать телефон desk из файлов firmware/
build_qemu = ['env', 'W810_WORK=' + work, 'bash', 'scripts/build-qemu.sh']
if windows
    run_target('qemu', command: ['wsl.exe', '-d', distro, '-u', 'root', '--cd', root, '--exec'] + build_qemu)
else
    run_target('qemu', command: ['env', '-C', root] + build_qemu)
endif
run_target('phone', command: [fw, 'setup', 'desk',
    files('patches/Full_phone_functions_without_Sim_W810_R4EA031.vkp', 'patches/nosim-heap-fix_w810_r4ea031.vkp')])
