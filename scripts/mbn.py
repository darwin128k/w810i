"""mbn.py — чтение .mbn/.fbn (контейнер BABE v3/v4). Исходные файлы только читаются."""
import struct

BASE, END, BANK = 0x44000000, 0x48000000, 0x02000000


def records(path):
    """Записи (адрес, байты) по возрастанию адресов."""
    data = path.read_bytes()
    if len(data) < 0x380 or data[:3] != b"\xba\xbe\x00" or data[3] not in (3, 4):
        raise ValueError(f"{path}: это не BABE v3/v4")
    count, = struct.unpack_from("<I", data, 0x2E8)
    if not 0 < count <= 4096:
        raise ValueError(f"{path}: неверное число записей")
    pos, out = 0x380 + count * (20 if data[3] == 4 else 1), []
    for i in range(count):
        if pos + 8 > len(data):
            raise ValueError(f"{path}: файл обрывается на записи {i}")
        addr, size = struct.unpack_from("<II", data, pos)
        pos += 8
        if not 0 < size <= 0x10000 or pos + size > len(data) or not BASE <= addr < addr + size <= END:
            raise ValueError(f"{path}: неверная запись {i}: {addr:#x}, {size:#x}")
        out.append((addr, data[pos:pos + size]))
        pos += size
    out.sort()
    for (a, x), (b, _) in zip(out, out[1:]):
        if a + len(x) > b:
            raise ValueError(f"{path}: записи перекрываются")
    return out


def chunks(items):
    """Склеивает соседние записи, но не через границу банка в 32 МБ."""
    result = []
    for addr, data in items:
        while data:
            limit = BASE + BANK if addr < BASE + BANK else END
            part, data = data[:limit - addr], data[limit - addr:]
            if result and result[-1][0] + len(result[-1][1]) == addr and (result[-1][0] - BASE) // BANK == (addr - BASE) // BANK:
                result[-1][1].extend(part)
            else:
                result.append((addr, bytearray(part)))
            addr += len(part)
    return result
