# Рядом с firmware.bin кладёт firmware.bin.gz — для OTA на платах с флешем 1 МБ.
# Обычный образ туда не помещается (нужно место под вторую копию), а сжатый —
# помещается: ядро ESP8266 принимает .gz и распаковывает его при установке.
import gzip
import shutil

Import("env")


def make_gzip(source, target, env):
    bin_path = str(target[0])
    with open(bin_path, "rb") as src, gzip.open(bin_path + ".gz", "wb", compresslevel=9) as dst:
        shutil.copyfileobj(src, dst)
    print("Compressed firmware for OTA: " + bin_path + ".gz")


env.AddPostAction("$BUILD_DIR/${PROGNAME}.bin", make_gzip)
