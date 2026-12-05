from pathlib import Path
from subprocess import check_output

Import("env")

engine = Path(env.subst("$PROJECT_LIBDEPS_DIR")) / env["PIOENV"] / "doomgeneric"
# Build the upstream engine manifest, minus the X11 entry point, generic
# framebuffer allocation and hosted WAD backend.
makefile = (engine / "Makefile").read_text()
objects = next(line.split("=", 1)[1] for line in makefile.splitlines()
               if line.startswith("SRC_DOOM =")).split()
patches = {"d_main.c": "doomgeneric-scene-cuts.patch",
           "i_sound.c": "doomgeneric-d177-buzzer.patch",
           "w_wad.c": "doomgeneric-d177-wad.patch",
           "z_zone.c": "doomgeneric-zone-wrap.patch"}
if env["PIOENV"] == "d177-profile-wadtrace":
    patches["r_data.c"] = "doomgeneric-trace-texture.patch"
    env.Append(CPPPATH=["src/doom"])
if env["PIOENV"] == "d177-profile-render":
    patches["r_data.c"] = "doomgeneric-profile-render.patch"
    env.Append(CPPPATH=["src/doom"], LINKFLAGS=[f"-Wl,--wrap={symbol}" for symbol in (
        "R_RenderPlayerView", "R_RenderBSPNode", "R_DrawPlanes", "R_DrawMasked",
    )])
exclude = {"doomgeneric_xlib.o", "doomgeneric.o", "w_file_stdc.o", "f_wipe.o"}
exclude.update(Path(name).with_suffix(".o").name for name in patches)
sources = [f"+<{Path(obj).with_suffix('.c')}>" for obj in objects if obj not in exclude]

# The unused vendor crypto driver exports the same SHA1 symbols as Doom.
env.AddBuildMiddleware(lambda node: None, "*/SDK/src/air105_crypt.c")
env.Append(CPPPATH=[str(engine)], CPPDEFINES=["CMAP256", "SIMPLEDOOM_BUZZER",
                                            ("DOOMGENERIC_RESX", 320), ("DOOMGENERIC_RESY", 200)])
env.Append(LINKFLAGS=[f"-Wl,--wrap={symbol}" for symbol in (
    "I_ZoneBase", "I_Error", "I_FinishUpdate", "M_FileExists",
)])
if env["PIOENV"].startswith("d177-profile"):
    env.Append(CPPDEFINES=["SIMPLEDOOM_PROFILE"], LINKFLAGS=["-Wl,--wrap=TryRunTics"])
env.BuildSources("$BUILD_DIR/doomgeneric", str(engine), src_filter=sources)

# Patch only the build copy; keep PlatformIO's cached dependency immutable.
project = Path(env.subst("$PROJECT_DIR"))
patched_dir = Path(env.subst("$BUILD_DIR")) / "patched"
patched_dir.mkdir(parents=True, exist_ok=True)
for name, patch in patches.items():
    original = engine / name
    patched = patched_dir / name
    source = check_output(["patch", "--silent", "--batch", "--fuzz=0",
                           "--output=-", str(original), str(project / "patches" / patch)])
    if not patched.exists() or patched.read_bytes() != source:
        patched.write_bytes(source)
env.BuildSources("$BUILD_DIR/doom-overrides", str(patched_dir),
                 src_filter=[f"+<{name}>" for name in patches])
