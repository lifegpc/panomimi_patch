project('おにいちゃんコンティニュー_r1', default_options : ['cpp_std=c++17'])
add_languages('c', 'cpp', required: true)

zlib = subproject('zlib', required: true)
utils = subproject('utils', required: true)
detours = subproject('detours', required: true)
if get_option('zstd')
    zstd = subproject('zstd', required: true)
    xp3vfs = subproject('xp3vfs', required: true, default_options : ['zstd=true'])
else
    xp3vfs = subproject('xp3vfs', required: true, default_options : ['zstd=false'])
endif

zlib_dep = zlib.get_variable('zlib_dep')
utils_dep = utils.get_variable('utils_dep')
detours_dep = detours.get_variable('detours_dep')
xp3vfs_dep = xp3vfs.get_variable('xp3vfs_dep')

deps = [
    zlib_dep,
    utils_dep,
    xp3vfs_dep,
    detours_dep,
]

cc = meson.get_compiler('c')

MSVC = cc.get_id() == 'msvc'
if MSVC
    add_project_arguments('/utf-8', language: 'c')
    add_project_arguments('/utf-8', language: 'cpp')
endif

windows = import('windows')
winres = windows.compile_resources('winres.rc')

shared_library('おにいちゃんコンティニュー_r1',
    files(['dllmain.cpp', 'vfs.hpp', 'vfs.cpp']),
    c_args: ['-DVFSNAME="おにいちゃんコンティニュー_r1.xp3"'],
    cpp_args: ['-DVFSNAME="おにいちゃんコンティニュー_r1.xp3"'],
    dependencies: deps,
    name_prefix: '',
)

executable('おにいちゃんコンティニュー_r1',
    files(['main.cpp']) + winres,
    c_args: ['-DDLLNAME=L"おにいちゃんコンティニュー_r1.dll"'],
    cpp_args: ['-DDLLNAME=L"おにいちゃんコンティニュー_r1.dll"'],
    name_prefix: '',
    win_subsystem: 'windows',
)

