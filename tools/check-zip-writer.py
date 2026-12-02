#!/usr/bin/env python3
"""Read what the ZIP writer in libzukomp.a wrote, with Python's zipfile (#174).

    python3 tools/check-zip-writer.py DIR

tools/check-linking.sh has tools/zukomplink write the same members through
each of miniz's writer paths into DIR/*.zip, and the members' bytes and
given times into DIR/expected/ and DIR/expected.tsv. This reads every
archive with a reader that shares no code with miniz and checks, per
archive:

  - zipfile opens it and testzip() finds no member whose CRC-32 is wrong;
  - the entries are the expected names, in the order written;
  - each member reads back to the expected bytes, and the CRC-32 the
    central directory records is zlib.crc32() of those bytes;
  - each member's date_time is the given time's UTC calendar fields (the
    seconds halved, as DOS fields hold them), or all zero when no time was
    given. zipfile decodes the fields without a time zone, so this checks
    the UTC rule of patch 0007 independently of miniz and of R.

Exits non-zero on the first archive that fails. Needs only the standard
library.
"""
import os
import sys
import time
import zipfile
import zlib


def expected_date_time(seconds):
    if seconds == "NA":
        return (1980, 0, 0, 0, 0, 0)
    t = time.gmtime(int(seconds))
    return (t.tm_year, t.tm_mon, t.tm_mday, t.tm_hour, t.tm_min,
            t.tm_sec - t.tm_sec % 2)


def main(argv):
    if len(argv) != 2:
        sys.stderr.write(__doc__)
        return 2
    root = argv[1]
    rows = []
    with open(os.path.join(root, "expected.tsv"), encoding="utf-8") as f:
        header = f.readline().rstrip("\n").split("\t")
        if header != ["name", "file", "mtime"]:
            raise SystemExit("expected.tsv: unexpected header %r" % header)
        for line in f:
            name, file, mtime = line.rstrip("\n").split("\t")
            with open(os.path.join(root, "expected", file), "rb") as g:
                rows.append((name, g.read(), mtime))

    archives = sorted(p for p in os.listdir(root) if p.endswith(".zip"))
    if not archives:
        raise SystemExit("no archives in %s" % root)

    for archive in archives:
        path = os.path.join(root, archive)
        with zipfile.ZipFile(path) as z:
            bad = z.testzip()
            if bad is not None:
                raise SystemExit("%s: %s fails its CRC-32" % (archive, bad))
            infos = z.infolist()
            names = [i.filename for i in infos]
            want = [r[0] for r in rows]
            if names != want:
                raise SystemExit("%s: entries %r, expected %r"
                                 % (archive, names, want))
            for info, (name, data, mtime) in zip(infos, rows):
                got = z.read(info)
                if got != data:
                    raise SystemExit("%s: %s reads %d bytes that differ from "
                                     "the %d written"
                                     % (archive, name, len(got), len(data)))
                if info.CRC != zlib.crc32(data):
                    raise SystemExit("%s: %s records CRC-32 %08x, the bytes "
                                     "give %08x" % (archive, name, info.CRC,
                                                    zlib.crc32(data)))
                if info.date_time != expected_date_time(mtime):
                    raise SystemExit("%s: %s has date_time %r, expected %r "
                                     "(UTC of %s)"
                                     % (archive, name, info.date_time,
                                        expected_date_time(mtime), mtime))
        print("check-zip-writer: %s: %d members read back, CRC-32 and UTC "
              "times as written" % (archive, len(rows)))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
