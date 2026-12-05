# Передаёт версию прошивки (YYMMDD_HHMM, время сборки) в S_OTA.cpp как FW_BUILD_VERSION.
#
# Раньше версия бралась из __DATE__/__TIME__ внутри S_OTA.cpp — это время компиляции
# ЭТОГО файла. При инкрементальной сборке он не пересобирался, и версия «застревала».
# Здесь define добавляется только к S_OTA.cpp: когда версия меняется, меняется команда
# компиляции, SCons пересобирает этот файл, остальной проект не трогается.
import datetime

Import("env")

version = datetime.datetime.now().strftime("%y%m%d_%H%M")
print("Firmware version: " + version)


def add_version(env, node):
    return env.Object(
        node,
        CPPDEFINES=list(env.get("CPPDEFINES", [])) + [("FW_BUILD_VERSION", '\\"%s\\"' % version)],
    )


env.AddBuildMiddleware(add_version, "*S_OTA.cpp")
