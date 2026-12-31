# Reads a witness's file. Used by `releve` and by the tests.
import struct
HEAD = struct.Struct("<12Q")
NAMES = ("magic steps still_laps still_bad ring_laps ring_bad first_bad_page first_bad_step first_bad_kind "
         "started now holds").split()
HOLDS = 32768

def read(raw):
    told = dict(zip(NAMES, HEAD.unpack_from(raw)))
    if told["magic"] != 0x73736e74697721:
        raise ValueError("no witness there yet")
    n = min(told["holds"], HOLDS)
    pairs = struct.unpack_from(f"<{2*n}Q", raw, HEAD.size)
    told["hold"] = sorted((pairs[2*i], pairs[2*i+1]) for i in range(n))
    return told
