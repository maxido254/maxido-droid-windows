"""Step 1: report what an APK needs before we can run it."""
import sys, zipfile

def inspect(path):
    with zipfile.ZipFile(path) as z:
        names = z.namelist()
    dex = [n for n in names if n.startswith('classes') and n.endswith('.dex')]
    libs = {}
    for n in names:
        parts = n.split('/')
        if len(parts) == 3 and parts[0] == 'lib' and n.endswith('.so'):
            libs.setdefault(parts[1], []).append(parts[2])
    return dex, libs

def main():
    if len(sys.argv) != 2:
        sys.exit('usage: python apkinfo.py app.apk')
    dex, libs = inspect(sys.argv[1])
    print(f'Java code files (dex): {len(dex)}')
    if not libs:
        print('Native libraries: none (good first test app)')
        return
    for abi, files in sorted(libs.items()):
        print(f'{abi}: {len(files)} native libraries')
        for f in sorted(files):
            print('   ', f)
    if 'x86_64' not in libs:
        print('No x86_64 build: its native code would need CPU translation on your PC.')

if __name__ == '__main__':
    main()
