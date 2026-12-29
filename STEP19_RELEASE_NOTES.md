# Step 19 — APK package staging (partial)

This increment adds a native C++ package-staging boundary to the Windows-native host.

## Implemented

- Read the package name, version code/name, SDK requirements, launcher activity, DEX inventory and native ABI inventory from a validated APK.
- Stage a validated copy as `<install-root>/<package>/base.apk`.
- Re-inspect the copied APK to guard against source mutation while copying.
- Create a per-package `data` directory and escaped `package.ini` metadata.
- Replace staged versions using temporary sibling directories and rename/rollback semantics.
- Remove a staged package only when its package identifier is a safe application ID and its destination is a real directory, not a symlink.
- Add `apk-package install` and `apk-package uninstall` CLI commands.
- Add a Win32 GUI action labelled “Stage APK (not launch)” that runs on the background worker.

## Not implemented

This is not PackageManager installation and does not execute APKs. There is no Android UID/SELinux model, APK signature verification, split APK handling, Android runtime, ART, JNI loader, Android linker namespace, framework service manager, ARM translation, GLES/Vulkan bridge, Android audio stack or app lifecycle. TikTok and Payback 3 remain untested.

## Verification in this session

- GCC 14 C++20 build of portable inspector and package manager: passed.
- CTest parser/staging suite: 1/1 passed.
- Python regression suite: 14/14 passed.
- Native MSVC build and Win32 GUI/API tests: not run in this Linux environment.
