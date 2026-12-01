from pathlib import Path
from subprocess import check_output

Import("env")

engine = Path(env.subst("$PROJECT_LIBDEPS_DIR")) / env["PIOENV"] / "doomgeneric"
# Build the upstream engine manifest, minus the X11 entry point, generic
# framebuffer allocation and hosted WAD backend.
makefile = (engine / "Makefile").read_text()
objects = next(line.split("=", 1)[1] for line in makefile.splitlines()
               if line.startswith("SRC_DOOM =")).split()
exclude = {"doomgeneric_xlib.o", "doomgeneric.o", "w_file_stdc.o", "d_main.o", "f_wipe.o"}
sources = [f"+<{Path(obj).with_suffix('.c')}>" for obj in objects if obj not in exclude]

# The unused vendor crypto driver exports the same SHA1 symbols as Doom.
env.AddBuildMiddleware(lambda node: None, "*/SDK/src/air105_crypt.c")
env.Append(CPPPATH=[str(engine)], CPPDEFINES=["CMAP256", ("DOOMGENERIC_RESX", 320),
                                            ("DOOMGENERIC_RESY", 200)])
env.Append(LINKFLAGS=[f"-Wl,--wrap={symbol}" for symbol in (
    "I_ZoneBase", "I_Error", "I_FinishUpdate", "M_FileExists",
)])
env.BuildSources("$BUILD_DIR/doomgeneric", str(engine), src_filter=sources)

# Patch only the build copy; keep PlatformIO's cached dependency immutable.
project = Path(env.subst("$PROJECT_DIR"))
patched_dir = Path(env.subst("$BUILD_DIR")) / "patched"
patched_dir.mkdir(parents=True, exist_ok=True)
original = engine / "d_main.c"
patch = project / "patches" / "doomgeneric-scene-cuts.patch"
patched = patched_dir / original.name
source = check_output(["patch", "--silent", "--batch", "--fuzz=0",
                       "--output=-", str(original), str(patch)])
if not patched.exists() or patched.read_bytes() != source:
    patched.write_bytes(source)
env.BuildSources("$BUILD_DIR/doom-overrides", str(patched_dir), src_filter=["+<d_main.c>"])
