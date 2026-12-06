Import("env")

# PlatformIO applies -flto from build_flags only when compiling.
env.Append(LINKFLAGS=["-flto"])
