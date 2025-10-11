# 编译方法
打开 x86 Native Tools Command Prompt for VS XXXX
```batch
meson setup build -Ddefault_library=static -Db_vscrt=static_from_buildtype --buildtype release -Dauto_features=disabled
cd build
meson compile
```
把资源分别用xp3格式打包成 `おにいちゃんコンティニュー_r1.xp3`
