"""Cross-compile the engine and package a locally signed arm64 debug APK."""

import os
import shutil
import subprocess
import tarfile
import tempfile
import zipfile
from pathlib import Path

ANDROID = Path(__file__).resolve().parent
ROOT = ANDROID.parent
BUILD = ROOT / "build/android"
SOURCES = BUILD / "downloads"
PREFIX = BUILD / "prefix"
sdk = os.environ.get("ANDROID_HOME") or os.environ.get("ANDROID_SDK_ROOT")
if not sdk:
    raise SystemExit("Set ANDROID_HOME to the Android SDK directory.")
SDK = Path(sdk).resolve()
NDK = Path(os.environ.get("ANDROID_NDK_HOME", SDK / "ndk/28.2.13676358"))
TOOLS = SDK / "build-tools/35.0.1"
ANDROID_JAR = SDK / "platforms/android-35/android.jar"
for required in (TOOLS / "aapt2", ANDROID_JAR, NDK / "build/cmake/android.toolchain.cmake"):
    if not required.is_file():
        raise SystemExit(f"Missing Android SDK component at {required}")
LLVM = next((NDK / "toolchains/llvm/prebuilt").glob("*/bin"))
JOBS = os.environ.get("CMAKE_BUILD_PARALLEL_LEVEL", str(os.cpu_count() or 4))
MAKE = shutil.which("gmake") or "make"
SDL = "SDL3-3.4.4"


def run(*args, **kwargs):
    subprocess.run(args, check=True, **kwargs)


def source(directory, url):
    path = SOURCES / directory
    if not path.exists():
        SOURCES.mkdir(parents=True, exist_ok=True)
        archive = SOURCES / (directory + (".tar.xz" if url.endswith(".xz") else ".tar.gz"))
        if not archive.exists():
            temporary = archive.with_suffix(".part")
            run("curl", "--fail", "--location", "--retry", "3", "-o", temporary, url)
            temporary.replace(archive)
        # A cancelled extraction must not be reused on the next build.
        with tempfile.TemporaryDirectory(dir=SOURCES) as tmp, tarfile.open(archive) as tar:
            tar.extractall(tmp, filter="data")
            (Path(tmp) / directory).rename(path)
    return path


def cmake(src, build, *options, target="install"):
    run(
        "cmake",
        "-S",
        src,
        "-B",
        build,
        "-G",
        "Ninja",
        f"-DCMAKE_TOOLCHAIN_FILE={NDK}/build/cmake/android.toolchain.cmake",
        "-DANDROID_PLATFORM=android-28",
        "-DANDROID_ABI=arm64-v8a",
        "-DANDROID_STL=c++_shared",
        "-DCMAKE_BUILD_TYPE=Release",
        "-DCMAKE_POLICY_VERSION_MINIMUM=3.10",
        f"-DCMAKE_INSTALL_PREFIX={PREFIX}",
        "-DCMAKE_INSTALL_LIBDIR=lib",
        "-DCMAKE_POSITION_INDEPENDENT_CODE=ON",
        f"-DCMAKE_FIND_ROOT_PATH={PREFIX}",
        f"-DCMAKE_PREFIX_PATH={PREFIX}",
        *options,
    )
    run("cmake", "--build", build, "-j", JOBS, "--target", target)


def dependencies():
    PREFIX.mkdir(parents=True, exist_ok=True)
    env = dict(os.environ, PATH=str(LLVM) + os.pathsep + os.environ["PATH"], ANDROID_NDK_ROOT=str(NDK))
    ssl = source(
        "openssl-3.5.6",
        "https://github.com/openssl/openssl/releases/download/openssl-3.5.6/openssl-3.5.6.tar.gz",
    )
    if not (PREFIX / "lib/libcrypto.a").exists():
        run(
            "perl",
            "Configure",
            "android-arm64",
            "-D__ANDROID_API__=28",
            "-Wno-macro-redefined",
            "no-shared",
            "no-tests",
            "no-ssl",
            "no-apps",
            "no-dso",
            "no-module",
            "--libdir=lib",
            "--prefix=/",
            cwd=ssl,
            env=env,
        )
        run(MAKE, "-s", "-j", JOBS, "install_dev", f"DESTDIR={PREFIX}", cwd=ssl, env=env)

    def install(name, url, *options):
        src = source(name, url)
        out = BUILD / name
        if not (out / "install_manifest.txt").exists():
            cmake(src, out, *options)

    install(
        SDL,
        "https://github.com/libsdl-org/SDL/releases/download/release-3.4.4/SDL3-3.4.4.tar.gz",
        "-DSDL_ANDROID_JAR=OFF",
        "-DSDL_TEST_LIBRARY=OFF",
        "-DSDL_VULKAN=ON",
        "-DSDL_GPU=ON",
    )
    install(
        "libyaml-0.2.5",
        "https://codeload.github.com/yaml/libyaml/tar.gz/refs/tags/0.2.5",
        "-DBUILD_TESTING=OFF",
    )
    install(
        "libxml2-2.14.6",
        "https://download.gnome.org/sources/libxml2/2.14/libxml2-2.14.6.tar.xz",
        "-DBUILD_SHARED_LIBS=OFF",
        "-DCMAKE_INSTALL_SYSCONFDIR=/etc",
        "-DLIBXML2_WITH_PROGRAMS=OFF",
        "-DLIBXML2_WITH_TESTS=OFF",
        "-DLIBXML2_WITH_PYTHON=OFF",
        "-DLIBXML2_WITH_ZLIB=OFF",
    )
    install(
        "libjpeg-turbo-3.1.3",
        "https://github.com/libjpeg-turbo/libjpeg-turbo/releases/download/3.1.3/libjpeg-turbo-3.1.3.tar.gz",
        "-DENABLE_SHARED=OFF",
        "-DWITH_TURBOJPEG=OFF",
        "-DWITH_TOOLS=OFF",
        "-DWITH_TESTS=OFF",
    )
    install(
        "openal-soft-1.25.1",
        "https://codeload.github.com/kcat/openal-soft/tar.gz/refs/tags/1.25.1",
        "-DALSOFT_EXAMPLES=OFF",
        "-DALSOFT_UTILS=OFF",
        "-DALSOFT_ENABLE_MODULES=OFF",
        "-DALSOFT_REQUIRE_OPENSL=ON",
        "-DALSOFT_BACKEND_OBOE=OFF",
    )

    install(
        "libogg-1.3.6", "https://downloads.xiph.org/releases/ogg/libogg-1.3.6.tar.xz", "-DBUILD_TESTING=OFF"
    )
    install("libvorbis-1.3.7", "https://downloads.xiph.org/releases/vorbis/libvorbis-1.3.7.tar.xz")
    ffmpeg = source("ffmpeg-7.1.3", "https://ffmpeg.org/releases/ffmpeg-7.1.3.tar.xz")
    if not (PREFIX / "lib/libavformat.a").exists():
        # Local music, voice tracks and cutscenes only.
        run(
            "./configure",
            "--target-os=android",
            "--arch=aarch64",
            "--enable-cross-compile",
            "--cc=aarch64-linux-android28-clang",
            "--ar=llvm-ar",
            "--nm=llvm-nm",
            "--strip=llvm-strip",
            "--ranlib=llvm-ranlib",
            f"--prefix={PREFIX}",
            "--enable-pic",
            "--disable-shared",
            "--disable-autodetect",
            "--disable-network",
            "--disable-programs",
            "--disable-doc",
            "--disable-avdevice",
            "--disable-avfilter",
            "--disable-everything",
            "--enable-protocol=file",
            "--enable-demuxer=mpegps,mpegvideo,asf,ogg,mp3,wav",
            "--enable-parser=mpegaudio,mpegvideo,vorbis",
            "--enable-decoder=mpeg1video,mpeg2video,mp2,mp3,wmav1,wmav2,vorbis,pcm_s16le",
            cwd=ffmpeg,
            env=env,
        )
        run(MAKE, "-j", JOBS, "install", cwd=ffmpeg, env=env)


def package(tmp):
    classes = tmp / "classes"
    java = SOURCES / SDL / "android-project/app/src/main/java"
    run(
        "javac",
        "--release",
        "11",
        "-encoding",
        "UTF-8",
        "-classpath",
        ANDROID_JAR,
        "-d",
        classes,
        *java.rglob("*.java"),
        *(ANDROID / "src").rglob("*.java"),
    )
    run(TOOLS / "d8", "--min-api", "28", "--lib", ANDROID_JAR, "--output", tmp, *classes.rglob("*.class"))
    run(TOOLS / "aapt2", "compile", "--dir", ANDROID / "res", "-o", tmp / "resources.zip")
    raw = tmp / "base.apk"
    run(
        TOOLS / "aapt2",
        "link",
        "-I",
        ANDROID_JAR,
        "--manifest",
        ANDROID / "AndroidManifest.xml",
        "-o",
        raw,
        tmp / "resources.zip",
    )
    with zipfile.ZipFile(raw, "a") as apk:
        apk.write(tmp / "classes.dex", "classes.dex")
        for library in (
            BUILD / "engine/libmain.so",
            PREFIX / "lib/libSDL3.so",
            PREFIX / "lib/libopenal.so",
            LLVM.parent / "sysroot/usr/lib/aarch64-linux-android/libc++_shared.so",
        ):
            run(LLVM / "llvm-strip", "--strip-unneeded", "-o", tmp / library.name, library)
            apk.write(tmp / library.name, "lib/arm64-v8a/" + library.name)
        for notice in (
            "*/LICENSE*",
            "*/COPYING",
            "*/COPYING.LGPLv2.1",
            "*/License",
            "*/Copyright",
            "*/README.ijg",
        ):
            for path in SOURCES.glob(notice):
                apk.write(
                    path, "assets/licenses/" + path.relative_to(SOURCES).as_posix(), zipfile.ZIP_DEFLATED
                )

    key = BUILD / "debug.keystore"
    if not key.exists():
        run(
            "keytool",
            "-genkeypair",
            "-keystore",
            key,
            "-alias",
            "androiddebugkey",
            "-dname",
            "CN=Android Debug",
            "-keyalg",
            "RSA",
            "-keysize",
            "2048",
            "-validity",
            "10000",
            "-storepass",
            "android",
            "-keypass",
            "android",
        )
    aligned = tmp / "aligned.apk"
    output = BUILD / "x3-arm64.apk"
    run(TOOLS / "zipalign", "-P", "16", "4", raw, aligned)
    run(
        TOOLS / "apksigner",
        "sign",
        "--ks",
        key,
        "--ks-pass",
        "pass:android",
        "--v4-signing-enabled",
        "false",
        "--out",
        output,
        aligned,
    )
    run(TOOLS / "apksigner", "verify", output)
    run(TOOLS / "zipalign", "-c", "-P", "16", "4", output)
    print(output)


if __name__ == "__main__":
    dependencies()
    glslc = next((NDK / "shader-tools").glob("*/glslc"))
    cmake(ROOT, BUILD / "engine", f"-DX3_GLSLC={glslc}", target="x3_game")
    with tempfile.TemporaryDirectory(dir=BUILD) as directory:
        package(Path(directory))
