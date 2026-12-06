from concurrent.futures import ThreadPoolExecutor, as_completed
import os, subprocess, sys
from pathlib import Path

root = Path(__file__).resolve().parent
if len(sys.argv) != 4:
    sys.exit("Usage: build-windows-mingw.py <JUCE checkout> <llvm-mingw bin> <build directory>")

sdk = Path(sys.argv[1]).resolve() / "modules"
tooldir = Path(sys.argv[2]).resolve()
build = Path(sys.argv[3]).resolve()
out = build / "win-obj"
out.mkdir(parents=True, exist_ok=True)
shims = out / "case-shims"
shims.mkdir(exist_ok=True)
(shims / "Dbghelp.h").write_text("#include <dbghelp.h>\n")
project = root
flags = ["-O2","-DNDEBUG","-D_NDEBUG","-DWIN32_LEAN_AND_MEAN",
         "-DJUCE_USE_CAMERA=0", "-I",str(out/"case-shims"), "-I",str(sdk),
         "-I",str(sdk/"juce_audio_processors_headless/format_types/VST3_SDK"),
         "-include",str(root/"OrbitBuildDefines.h"),"-ffunction-sections","-fdata-sections"]
sources = [project/"Plugin.cpp"]
names = ("juce_core", "juce_events", "juce_graphics", "juce_data_structures",
         "juce_audio_basics", "juce_audio_processors_headless", "juce_audio_processors",
         "juce_gui_basics", "juce_gui_extra")
sources += [sdk / name / (name + ".cpp") for name in names]
sources += [sdk / name / (file + ext) for name,file,ext in [
    ("juce_core","juce_core_CompilationTime",".cpp"),
    ("juce_graphics","juce_graphics_Harfbuzz",".cpp"),
    ("juce_graphics","juce_graphics_Sheenbidi",".c"),
    ("juce_audio_plugin_client","juce_audio_plugin_client_VST3",".cpp"),
]]
def compile_one(source):
    dest = out/(source.stem+".o")
    deps = [source, root/"OrbitBuildDefines.h"]
    if source.parent == project: deps.extend(project.glob("*.h")); deps.extend(project.glob("*.inc"))
    if dest.exists() and dest.stat().st_mtime >= max(p.stat().st_mtime for p in deps): return dest
    c = source.suffix == ".c"
    tmp = dest.with_suffix(".tmp")
    with open(out/(source.stem+".log"),"w") as log:
        print("Compile", source.stem, flush=True)
        command = [str(tooldir/("x86_64-w64-mingw32-clang" if c else "x86_64-w64-mingw32-clang++")),
                   "-std=c11" if c else "-std=c++20",*flags,"-c",str(source),"-o",str(tmp)]
        result = subprocess.run(command,stdout=log,stderr=subprocess.STDOUT)
    if result.returncode:
        print((out/(source.stem+".log")).read_text()[-6500:],flush=True)
        raise RuntimeError(source.name)
    tmp.replace(dest)
    return dest
with ThreadPoolExecutor(max_workers=int(os.getenv("ORBIT_BUILD_JOBS","3"))) as pool:
    objects = [pool.submit(compile_one,p) for p in sources]
    for future in as_completed(objects): future.result()
bundle = build / "Windows/Orbit Board FX.vst3/Contents/x86_64-win"
bundle.mkdir(parents=True,exist_ok=True)
command = [str(tooldir/"x86_64-w64-mingw32-clang++"),"-shared","-static",
           "-Wl,--gc-sections","-Wl,--no-undefined","-Wl,--strip-all"]
command += [str(future.result()) for future in objects]
command += ["-l" + lib for lib in ("gdi32","gdiplus","msimg32","comdlg32","comctl32","ole32","oleaut32",
    "uuid","shell32","shlwapi","wininet","version","winmm","dwmapi","dxgi","dxguid","d2d1","dwrite","d3d11","dcomp","dbghelp",
    "windowscodecs","rpcrt4","ws2_32","bcrypt","crypt32","setupapi","imm32","userenv","propsys","advapi32")]
command += ["-o",str(bundle/"Orbit Board FX.vst3")]
subprocess.run(command,check=True)
