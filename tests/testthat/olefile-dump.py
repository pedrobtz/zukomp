# The reference reader for test-cfb.R (design section 7): Python's olefile
# lists and reads a Compound File, and this prints what it found, one line
# per storage or stream, for the test to compare with zuarchive's answer:
#
#   <path as UTF-8, hex> TAB <type: 1 storage, 2 stream> TAB <size>
#     TAB <modified time, seconds since 1970 UTC, or NA> TAB <bytes, hex,
#     or ERR when olefile refuses the stream>
#
# The path starts with the root entry's name, as zuarchive's do. olefile
# runs with raise_defects=DEFECT_INCORRECT, so it refuses what [MS-CFB]
# calls incorrect rather than reading around it. A file it cannot open at
# all prints the single line "OPEN-ERR". With a second argument "md5" the
# last column is the bytes' MD5 instead, for streams too large to print.
# Run with python -I.
import datetime
import hashlib
import sys

import olefile


def main(path, md5):
    try:
        ole = olefile.OleFileIO(path, raise_defects=olefile.DEFECT_INCORRECT)
    except Exception:
        sys.stdout.write("OPEN-ERR\n")
        return
    root = ole.root.name
    epoch = datetime.datetime(1970, 1, 1)
    out = []
    for parts in ole.listdir(streams=True, storages=True):
        name = "/".join([root] + parts).encode("utf-8").hex()
        kind = ole.get_type(parts)
        mtime = ole.getmtime(parts)
        shown = "NA" if mtime is None else "%.6f" % (
            (mtime - epoch).total_seconds())
        if kind == olefile.STGTY_STREAM:
            size = ole.get_size(parts)
            try:
                data = ole.openstream(parts).read()
                data = hashlib.md5(data).hexdigest() if md5 else data.hex()
            except Exception:
                data = "ERR"
        else:
            size = 0
            data = ""
        out.append("%s\t%d\t%d\t%s\t%s\n" % (name, kind, size, shown, data))
    sys.stdout.write("".join(out))


main(sys.argv[1], len(sys.argv) > 2 and sys.argv[2] == "md5")
