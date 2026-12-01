from os.path import join

Import("env")

# air105 lists CMSIS as optional but does not add its headers to the compiler.
cmsis = env.PioPlatform().get_package_dir("framework-cmsis")
env.Append(CPPPATH=[join(cmsis, "CMSIS", "Include")])

# The SDK delay driver interrupts every microsecond. The board driver owns
# SysTick and schedules one interrupt per millisecond instead.
env.AddBuildMiddleware(lambda node: None, "*/SDK/src/delay.c")
