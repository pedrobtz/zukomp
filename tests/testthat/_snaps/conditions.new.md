# abort_status() words every status for every format

    Code
      cat(out, sep = "\n")
    Output
      ZUAR_E_ARG, path:
        [zuarchive_error error condition]
        zuarchive's C core refused with status ZUAR_E_ARG while reading "a.bin". This is a bug in zuarchive: please report it.
      ZUAR_E_ARG, memory:
        [zuarchive_error error condition]
        zuarchive's C core refused with status ZUAR_E_ARG while reading the archive. This is a bug in zuarchive: please report it.
      ZUAR_E_OPEN, path:
        [zuarchive_error_not_found zuarchive_error error condition]
        Cannot open "a.bin": it does not exist or is not readable.
      ZUAR_E_OPEN, memory:
        [zuarchive_error_not_found zuarchive_error error condition]
        Cannot open the archive: it does not exist or is not readable.
      ZUAR_E_READ, path:
        [zuarchive_error_not_found zuarchive_error error condition]
        Cannot read "a.bin".
      ZUAR_E_READ, memory:
        [zuarchive_error_not_found zuarchive_error error condition]
        Cannot read the archive.
      ZUAR_E_NOMEM, path:
        [simpleError error condition]
        zuarchive: out of memory
      ZUAR_E_NOMEM, memory:
        [simpleError error condition]
        zuarchive: out of memory
      ZUAR_E_CHANGED, path:
        [zuarchive_error_format zuarchive_error error condition]
        The bytes of "a.bin" no longer have the format they had when the handle was opened.
      ZUAR_E_CHANGED, memory:
        [zuarchive_error_format zuarchive_error error condition]
        The bytes of the archive no longer have the format they had when the handle was opened.
      ZUAR_E_CLOSED, path:
        [zuarchive_error error condition]
        The archive handle is not open: it was released, or restored by unserialize() or readRDS(). Open the archive again.
      ZUAR_E_CLOSED, memory:
        [zuarchive_error error condition]
        The archive handle is not open: it was released, or restored by unserialize() or readRDS(). Open the archive again.
      ZUAR_E_MALFORMED, path:
        [zuarchive_error_malformed zuarchive_error error condition]
        Cannot read member "m/x.txt" of "a.bin": it is malformed (a truncated or inconsistent central directory, overlapping or out-of-bounds members, or compressed data that does not decode to the size declared).
      ZUAR_E_MALFORMED, memory:
        [zuarchive_error_malformed zuarchive_error error condition]
        Cannot read the archive: it is malformed (a truncated or inconsistent central directory, overlapping or out-of-bounds members, or compressed data that does not decode to the size declared).
      ZUAR_E_ENCRYPTED, path:
        [zuarchive_error_encrypted zuarchive_error error condition]
        Cannot read member "m/x.txt" of "a.bin": it is encrypted, which zuarchive does not read.
      ZUAR_E_ENCRYPTED, memory:
        [zuarchive_error_encrypted zuarchive_error error condition]
        Cannot read the archive: it is encrypted, which zuarchive does not read.
      ZUAR_E_UNSUPPORTED, path:
        [zuarchive_error_format zuarchive_error error condition]
        Cannot read member "m/x.txt" of "a.bin": it uses a compression method or feature zuarchive does not read (it reads stored, DEFLATE and Zstandard members).
      ZUAR_E_UNSUPPORTED, memory:
        [zuarchive_error_format zuarchive_error error condition]
        Cannot read the archive: it uses a compression method or feature zuarchive does not read (it reads stored, DEFLATE and Zstandard members).
      ZUAR_E_CRC, path:
        [zuarchive_error_crc zuarchive_error error condition]
        The bytes of member "m/x.txt" of "a.bin" do not match their CRC-32.
      ZUAR_E_CRC, memory:
        [zuarchive_error_crc zuarchive_error error condition]
        The bytes of the archive do not match their CRC-32.
      ZUAR_E_NO_MEMBER, path:
        [zuarchive_error_not_found zuarchive_error error condition]
        No member of "a.bin" is named "m/x.txt".
      ZUAR_E_NO_MEMBER, memory:
        [zuarchive_error_not_found zuarchive_error error condition]
        No member of the archive has the name asked for.
      ZUAR_E_DUPLICATE, path:
        [zuarchive_error_malformed zuarchive_error error condition]
        More than one member of "a.bin" is named "m/x.txt"; readers disagree on which one that name means, so zuarchive reads neither.
      ZUAR_E_DUPLICATE, memory:
        [zuarchive_error_malformed zuarchive_error error condition]
        More than one member of the archive has one name; readers disagree on which one that name means, so zuarchive reads neither.
      ZUAR_E_NAME, path:
        [zuarchive_error_path zuarchive_error error condition]
        A member name in "a.bin" contains a NUL byte.
      ZUAR_E_NAME, memory:
        [zuarchive_error_path zuarchive_error error condition]
        A member name in the archive contains a NUL byte.
      ZUAR_E_LIMIT_ENTRIES, path:
        [zuarchive_error_limit zuarchive_error error condition]
        Refusing member "m/x.txt" of "a.bin": it exceeds `max_entries` (members in the archive). See archive_limits().
      ZUAR_E_LIMIT_ENTRIES, memory:
        [zuarchive_error_limit zuarchive_error error condition]
        Refusing the archive: it exceeds `max_entries` (members in the archive). See archive_limits().
      ZUAR_E_LIMIT_MEMBER, path:
        [zuarchive_error_limit zuarchive_error error condition]
        Refusing member "m/x.txt" of "a.bin": it exceeds `max_member` (uncompressed bytes of one member). See archive_limits().
      ZUAR_E_LIMIT_MEMBER, memory:
        [zuarchive_error_limit zuarchive_error error condition]
        Refusing the archive: it exceeds `max_member` (uncompressed bytes of one member). See archive_limits().
      ZUAR_E_LIMIT_TOTAL, path:
        [zuarchive_error_limit zuarchive_error error condition]
        Refusing member "m/x.txt" of "a.bin": it exceeds `max_total` (uncompressed bytes of all members; of a tar in gzip, zstd or lz4, every byte it decodes to). See archive_limits().
      ZUAR_E_LIMIT_TOTAL, memory:
        [zuarchive_error_limit zuarchive_error error condition]
        Refusing the archive: it exceeds `max_total` (uncompressed bytes of all members; of a tar in gzip, zstd or lz4, every byte it decodes to). See archive_limits().
      ZUAR_E_LIMIT_RATIO, path:
        [zuarchive_error_limit zuarchive_error error condition]
        Refusing member "m/x.txt" of "a.bin": it exceeds `max_ratio` (uncompressed over compressed bytes of one member; of a tar in gzip, zstd or lz4, the bytes it decodes to over its own). See archive_limits().
      ZUAR_E_LIMIT_RATIO, memory:
        [zuarchive_error_limit zuarchive_error error condition]
        Refusing the archive: it exceeds `max_ratio` (uncompressed over compressed bytes of one member; of a tar in gzip, zstd or lz4, the bytes it decodes to over its own). See archive_limits().
      ZUAR_E_LIMIT_NAME, path:
        [zuarchive_error_limit zuarchive_error error condition]
        Refusing member "m/x.txt" of "a.bin": it exceeds `max_name` (bytes in one member name). See archive_limits().
      ZUAR_E_LIMIT_NAME, memory:
        [zuarchive_error_limit zuarchive_error error condition]
        Refusing the archive: it exceeds `max_name` (bytes in one member name). See archive_limits().
      ZUAR_E_SINK, path:
        [zuarchive_error error condition]
        zuarchive's C core refused with status ZUAR_E_SINK while reading "a.bin". This is a bug in zuarchive: please report it.
      ZUAR_E_SINK, memory:
        [zuarchive_error error condition]
        zuarchive's C core refused with status ZUAR_E_SINK while reading the archive. This is a bug in zuarchive: please report it.
      ZUAR_E_WRITE, path:
        [zuarchive_error error condition]
        Cannot write member "m/x.txt" of "a.bin".
      ZUAR_E_WRITE, memory:
        [zuarchive_error error condition]
        Cannot write the archive.
      ZUAR_E_PATH, path:
        [zuarchive_error_path zuarchive_error error condition]
        Refusing member "m/x.txt" of "a.bin": its name is not a safe relative path.
      ZUAR_E_PATH, memory:
        [zuarchive_error_path zuarchive_error error condition]
        Refusing the archive: its name is not a safe relative path.
      ZUAR_E_EXISTS, path:
        [zuarchive_error_path zuarchive_error error condition]
        Refusing to write member "m/x.txt" of "a.bin": something is already where it would go.
      ZUAR_E_EXISTS, memory:
        [zuarchive_error_path zuarchive_error error condition]
        Refusing to write the archive: something is already where it would go.
      ZUAR_E_UNWRITABLE, path:
        [zuarchive_error_format zuarchive_error error condition]
        Cannot write member "m/x.txt" of "a.bin" as a ZIP member.
      ZUAR_E_UNWRITABLE, memory:
        [zuarchive_error_format zuarchive_error error condition]
        Cannot write the archive as a ZIP member.
      ZUAR_E_COMPRESSED, path:
        [zuarchive_error_format zuarchive_error error condition]
        Cannot read "a.bin": it is compressed with bzip2, xz or compress, which zuarchive does not read (it reads a tar compressed with gzip, zstd or lz4). Decompress it first.
      ZUAR_E_COMPRESSED, memory:
        [zuarchive_error_format zuarchive_error error condition]
        Cannot read the archive: it is compressed with bzip2, xz or compress, which zuarchive does not read (it reads a tar compressed with gzip, zstd or lz4). Decompress it first.
      ZUAR_E_PRIVILEGE, path:
        [zuarchive_error_path zuarchive_error error condition]
        Cannot create the symbolic link member "m/x.txt" of "a.bin": this process may not create symbolic links (on Windows, that takes the SeCreateSymbolicLinkPrivilege privilege or Developer Mode). Extract with links = FALSE to refuse links instead.
      ZUAR_E_PRIVILEGE, memory:
        [zuarchive_error_path zuarchive_error error condition]
        Cannot create a symbolic link from the archive: this process may not create symbolic links (on Windows, that takes the SeCreateSymbolicLinkPrivilege privilege or Developer Mode). Extract with links = FALSE to refuse links instead.
      ZUAR_E_BUSY, path:
        [zuarchive_error error condition]
        zuarchive's C core refused with status ZUAR_E_BUSY while reading "a.bin". This is a bug in zuarchive: please report it.
      ZUAR_E_BUSY, memory:
        [zuarchive_error error condition]
        zuarchive's C core refused with status ZUAR_E_BUSY while reading the archive. This is a bug in zuarchive: please report it.

---

    Code
      cat(out, sep = "\n")
    Output
      ZUAR_E_ARG, path:
        [zuarchive_error error condition]
        zuarchive's C core refused with status ZUAR_E_ARG while reading "a.bin". This is a bug in zuarchive: please report it.
      ZUAR_E_ARG, memory:
        [zuarchive_error error condition]
        zuarchive's C core refused with status ZUAR_E_ARG while reading the archive. This is a bug in zuarchive: please report it.
      ZUAR_E_OPEN, path:
        [zuarchive_error_not_found zuarchive_error error condition]
        Cannot open "a.bin": it does not exist or is not readable.
      ZUAR_E_OPEN, memory:
        [zuarchive_error_not_found zuarchive_error error condition]
        Cannot open the archive: it does not exist or is not readable.
      ZUAR_E_READ, path:
        [zuarchive_error_not_found zuarchive_error error condition]
        Cannot read "a.bin".
      ZUAR_E_READ, memory:
        [zuarchive_error_not_found zuarchive_error error condition]
        Cannot read the archive.
      ZUAR_E_NOMEM, path:
        [simpleError error condition]
        zuarchive: out of memory
      ZUAR_E_NOMEM, memory:
        [simpleError error condition]
        zuarchive: out of memory
      ZUAR_E_CHANGED, path:
        [zuarchive_error_format zuarchive_error error condition]
        The bytes of "a.bin" no longer have the format they had when the handle was opened.
      ZUAR_E_CHANGED, memory:
        [zuarchive_error_format zuarchive_error error condition]
        The bytes of the archive no longer have the format they had when the handle was opened.
      ZUAR_E_CLOSED, path:
        [zuarchive_error error condition]
        The archive handle is not open: it was released, or restored by unserialize() or readRDS(). Open the archive again.
      ZUAR_E_CLOSED, memory:
        [zuarchive_error error condition]
        The archive handle is not open: it was released, or restored by unserialize() or readRDS(). Open the archive again.
      ZUAR_E_MALFORMED, path:
        [zuarchive_error_malformed zuarchive_error error condition]
        Cannot read member "m/x.txt" of "a.bin": it is malformed (a header whose checksum or numeric fields are wrong, a pax record that lies about its length, a member cut short by the end of the input, a pax or GNU long-name record with no member after it, or a gzip, zstd or lz4 stream that is corrupt, cut short or followed by other bytes).
      ZUAR_E_MALFORMED, memory:
        [zuarchive_error_malformed zuarchive_error error condition]
        Cannot read the archive: it is malformed (a header whose checksum or numeric fields are wrong, a pax record that lies about its length, a member cut short by the end of the input, a pax or GNU long-name record with no member after it, or a gzip, zstd or lz4 stream that is corrupt, cut short or followed by other bytes).
      ZUAR_E_ENCRYPTED, path:
        [zuarchive_error_encrypted zuarchive_error error condition]
        Cannot read member "m/x.txt" of "a.bin": it is encrypted, which zuarchive does not read.
      ZUAR_E_ENCRYPTED, memory:
        [zuarchive_error_encrypted zuarchive_error error condition]
        Cannot read the archive: it is encrypted, which zuarchive does not read.
      ZUAR_E_UNSUPPORTED, path:
        [zuarchive_error_format zuarchive_error error condition]
        Cannot read member "m/x.txt" of "a.bin": it is a sparse file, or a device, FIFO or other member that is not a file, directory or link, which zuarchive does not read.
      ZUAR_E_UNSUPPORTED, memory:
        [zuarchive_error_format zuarchive_error error condition]
        Cannot read the archive: it is a sparse file, or a device, FIFO or other member that is not a file, directory or link, which zuarchive does not read.
      ZUAR_E_CRC, path:
        [zuarchive_error_crc zuarchive_error error condition]
        The bytes of member "m/x.txt" of "a.bin" do not match the checksum of the gzip, zstd or lz4 stream that holds them.
      ZUAR_E_CRC, memory:
        [zuarchive_error_crc zuarchive_error error condition]
        The bytes of the archive do not match the checksum of the gzip, zstd or lz4 stream that holds them.
      ZUAR_E_NO_MEMBER, path:
        [zuarchive_error_not_found zuarchive_error error condition]
        No member of "a.bin" is named "m/x.txt".
      ZUAR_E_NO_MEMBER, memory:
        [zuarchive_error_not_found zuarchive_error error condition]
        No member of the archive has the name asked for.
      ZUAR_E_DUPLICATE, path:
        [zuarchive_error_malformed zuarchive_error error condition]
        More than one member of "a.bin" is named "m/x.txt"; readers disagree on which one that name means, so zuarchive reads neither.
      ZUAR_E_DUPLICATE, memory:
        [zuarchive_error_malformed zuarchive_error error condition]
        More than one member of the archive has one name; readers disagree on which one that name means, so zuarchive reads neither.
      ZUAR_E_NAME, path:
        [zuarchive_error_path zuarchive_error error condition]
        A member name in "a.bin" contains a NUL byte.
      ZUAR_E_NAME, memory:
        [zuarchive_error_path zuarchive_error error condition]
        A member name in the archive contains a NUL byte.
      ZUAR_E_LIMIT_ENTRIES, path:
        [zuarchive_error_limit zuarchive_error error condition]
        Refusing member "m/x.txt" of "a.bin": it exceeds `max_entries` (members in the archive). See archive_limits().
      ZUAR_E_LIMIT_ENTRIES, memory:
        [zuarchive_error_limit zuarchive_error error condition]
        Refusing the archive: it exceeds `max_entries` (members in the archive). See archive_limits().
      ZUAR_E_LIMIT_MEMBER, path:
        [zuarchive_error_limit zuarchive_error error condition]
        Refusing member "m/x.txt" of "a.bin": it exceeds `max_member` (uncompressed bytes of one member). See archive_limits().
      ZUAR_E_LIMIT_MEMBER, memory:
        [zuarchive_error_limit zuarchive_error error condition]
        Refusing the archive: it exceeds `max_member` (uncompressed bytes of one member). See archive_limits().
      ZUAR_E_LIMIT_TOTAL, path:
        [zuarchive_error_limit zuarchive_error error condition]
        Refusing member "m/x.txt" of "a.bin": it exceeds `max_total` (uncompressed bytes of all members; of a tar in gzip, zstd or lz4, every byte it decodes to). See archive_limits().
      ZUAR_E_LIMIT_TOTAL, memory:
        [zuarchive_error_limit zuarchive_error error condition]
        Refusing the archive: it exceeds `max_total` (uncompressed bytes of all members; of a tar in gzip, zstd or lz4, every byte it decodes to). See archive_limits().
      ZUAR_E_LIMIT_RATIO, path:
        [zuarchive_error_limit zuarchive_error error condition]
        Refusing member "m/x.txt" of "a.bin": it exceeds `max_ratio` (uncompressed over compressed bytes of one member; of a tar in gzip, zstd or lz4, the bytes it decodes to over its own). See archive_limits().
      ZUAR_E_LIMIT_RATIO, memory:
        [zuarchive_error_limit zuarchive_error error condition]
        Refusing the archive: it exceeds `max_ratio` (uncompressed over compressed bytes of one member; of a tar in gzip, zstd or lz4, the bytes it decodes to over its own). See archive_limits().
      ZUAR_E_LIMIT_NAME, path:
        [zuarchive_error_limit zuarchive_error error condition]
        Refusing member "m/x.txt" of "a.bin": it exceeds `max_name` (bytes in one member name). See archive_limits().
      ZUAR_E_LIMIT_NAME, memory:
        [zuarchive_error_limit zuarchive_error error condition]
        Refusing the archive: it exceeds `max_name` (bytes in one member name). See archive_limits().
      ZUAR_E_SINK, path:
        [zuarchive_error error condition]
        zuarchive's C core refused with status ZUAR_E_SINK while reading "a.bin". This is a bug in zuarchive: please report it.
      ZUAR_E_SINK, memory:
        [zuarchive_error error condition]
        zuarchive's C core refused with status ZUAR_E_SINK while reading the archive. This is a bug in zuarchive: please report it.
      ZUAR_E_WRITE, path:
        [zuarchive_error error condition]
        Cannot write member "m/x.txt" of "a.bin".
      ZUAR_E_WRITE, memory:
        [zuarchive_error error condition]
        Cannot write the archive.
      ZUAR_E_PATH, path:
        [zuarchive_error_path zuarchive_error error condition]
        Refusing member "m/x.txt" of "a.bin": its name is not a safe relative path.
      ZUAR_E_PATH, memory:
        [zuarchive_error_path zuarchive_error error condition]
        Refusing the archive: its name is not a safe relative path.
      ZUAR_E_EXISTS, path:
        [zuarchive_error_path zuarchive_error error condition]
        Refusing to write member "m/x.txt" of "a.bin": something is already where it would go.
      ZUAR_E_EXISTS, memory:
        [zuarchive_error_path zuarchive_error error condition]
        Refusing to write the archive: something is already where it would go.
      ZUAR_E_UNWRITABLE, path:
        [zuarchive_error_format zuarchive_error error condition]
        Cannot write member "m/x.txt" of "a.bin" as a ZIP member.
      ZUAR_E_UNWRITABLE, memory:
        [zuarchive_error_format zuarchive_error error condition]
        Cannot write the archive as a ZIP member.
      ZUAR_E_COMPRESSED, path:
        [zuarchive_error_format zuarchive_error error condition]
        Cannot read "a.bin": it is compressed with bzip2, xz or compress, which zuarchive does not read (it reads a tar compressed with gzip, zstd or lz4). Decompress it first.
      ZUAR_E_COMPRESSED, memory:
        [zuarchive_error_format zuarchive_error error condition]
        Cannot read the archive: it is compressed with bzip2, xz or compress, which zuarchive does not read (it reads a tar compressed with gzip, zstd or lz4). Decompress it first.
      ZUAR_E_PRIVILEGE, path:
        [zuarchive_error_path zuarchive_error error condition]
        Cannot create the symbolic link member "m/x.txt" of "a.bin": this process may not create symbolic links (on Windows, that takes the SeCreateSymbolicLinkPrivilege privilege or Developer Mode). Extract with links = FALSE to refuse links instead.
      ZUAR_E_PRIVILEGE, memory:
        [zuarchive_error_path zuarchive_error error condition]
        Cannot create a symbolic link from the archive: this process may not create symbolic links (on Windows, that takes the SeCreateSymbolicLinkPrivilege privilege or Developer Mode). Extract with links = FALSE to refuse links instead.
      ZUAR_E_BUSY, path:
        [zuarchive_error error condition]
        zuarchive's C core refused with status ZUAR_E_BUSY while reading "a.bin". This is a bug in zuarchive: please report it.
      ZUAR_E_BUSY, memory:
        [zuarchive_error error condition]
        zuarchive's C core refused with status ZUAR_E_BUSY while reading the archive. This is a bug in zuarchive: please report it.

---

    Code
      cat(out, sep = "\n")
    Output
      ZUAR_E_ARG, path:
        [zuarchive_error error condition]
        zuarchive's C core refused with status ZUAR_E_ARG while reading "a.bin". This is a bug in zuarchive: please report it.
      ZUAR_E_ARG, memory:
        [zuarchive_error error condition]
        zuarchive's C core refused with status ZUAR_E_ARG while reading the archive. This is a bug in zuarchive: please report it.
      ZUAR_E_OPEN, path:
        [zuarchive_error_not_found zuarchive_error error condition]
        Cannot open "a.bin": it does not exist or is not readable.
      ZUAR_E_OPEN, memory:
        [zuarchive_error_not_found zuarchive_error error condition]
        Cannot open the archive: it does not exist or is not readable.
      ZUAR_E_READ, path:
        [zuarchive_error_not_found zuarchive_error error condition]
        Cannot read "a.bin".
      ZUAR_E_READ, memory:
        [zuarchive_error_not_found zuarchive_error error condition]
        Cannot read the archive.
      ZUAR_E_NOMEM, path:
        [simpleError error condition]
        zuarchive: out of memory
      ZUAR_E_NOMEM, memory:
        [simpleError error condition]
        zuarchive: out of memory
      ZUAR_E_CHANGED, path:
        [zuarchive_error_format zuarchive_error error condition]
        The bytes of "a.bin" no longer have the format they had when the handle was opened.
      ZUAR_E_CHANGED, memory:
        [zuarchive_error_format zuarchive_error error condition]
        The bytes of the archive no longer have the format they had when the handle was opened.
      ZUAR_E_CLOSED, path:
        [zuarchive_error error condition]
        The archive handle is not open: it was released, or restored by unserialize() or readRDS(). Open the archive again.
      ZUAR_E_CLOSED, memory:
        [zuarchive_error error condition]
        The archive handle is not open: it was released, or restored by unserialize() or readRDS(). Open the archive again.
      ZUAR_E_MALFORMED, path:
        [zuarchive_error_malformed zuarchive_error error condition]
        Cannot read member "m/x.txt" of "a.bin": it is malformed (a header the format does not allow, a sector chain that loops or leaves the file, a directory tree that is not a tree, or a size its sectors cannot hold).
      ZUAR_E_MALFORMED, memory:
        [zuarchive_error_malformed zuarchive_error error condition]
        Cannot read the archive: it is malformed (a header the format does not allow, a sector chain that loops or leaves the file, a directory tree that is not a tree, or a size its sectors cannot hold).
      ZUAR_E_ENCRYPTED, path:
        [zuarchive_error_encrypted zuarchive_error error condition]
        Cannot read member "m/x.txt" of "a.bin": it is encrypted, which zuarchive does not read.
      ZUAR_E_ENCRYPTED, memory:
        [zuarchive_error_encrypted zuarchive_error error condition]
        Cannot read the archive: it is encrypted, which zuarchive does not read.
      ZUAR_E_UNSUPPORTED, path:
        [zuarchive_error_format zuarchive_error error condition]
        Cannot read member "m/x.txt" of "a.bin": it uses a compression method or feature zuarchive does not read (it reads stored, DEFLATE and Zstandard members).
      ZUAR_E_UNSUPPORTED, memory:
        [zuarchive_error_format zuarchive_error error condition]
        Cannot read the archive: it uses a compression method or feature zuarchive does not read (it reads stored, DEFLATE and Zstandard members).
      ZUAR_E_CRC, path:
        [zuarchive_error_crc zuarchive_error error condition]
        The bytes of member "m/x.txt" of "a.bin" do not match their CRC-32.
      ZUAR_E_CRC, memory:
        [zuarchive_error_crc zuarchive_error error condition]
        The bytes of the archive do not match their CRC-32.
      ZUAR_E_NO_MEMBER, path:
        [zuarchive_error_not_found zuarchive_error error condition]
        No member of "a.bin" is named "m/x.txt".
      ZUAR_E_NO_MEMBER, memory:
        [zuarchive_error_not_found zuarchive_error error condition]
        No member of the archive has the name asked for.
      ZUAR_E_DUPLICATE, path:
        [zuarchive_error_malformed zuarchive_error error condition]
        More than one member of "a.bin" is named "m/x.txt" (names differing only in case are one name); readers disagree on which one that name means, so zuarchive reads neither.
      ZUAR_E_DUPLICATE, memory:
        [zuarchive_error_malformed zuarchive_error error condition]
        More than one member of the archive has one name (names differing only in case are one name); readers disagree on which one that name means, so zuarchive reads neither.
      ZUAR_E_NAME, path:
        [zuarchive_error_path zuarchive_error error condition]
        A member name in "a.bin" is empty or contains a NUL character or a "/".
      ZUAR_E_NAME, memory:
        [zuarchive_error_path zuarchive_error error condition]
        A member name in the archive is empty or contains a NUL character or a "/".
      ZUAR_E_LIMIT_ENTRIES, path:
        [zuarchive_error_limit zuarchive_error error condition]
        Refusing member "m/x.txt" of "a.bin": it exceeds `max_entries` (members in the archive). See archive_limits().
      ZUAR_E_LIMIT_ENTRIES, memory:
        [zuarchive_error_limit zuarchive_error error condition]
        Refusing the archive: it exceeds `max_entries` (members in the archive). See archive_limits().
      ZUAR_E_LIMIT_MEMBER, path:
        [zuarchive_error_limit zuarchive_error error condition]
        Refusing member "m/x.txt" of "a.bin": it exceeds `max_member` (uncompressed bytes of one member). See archive_limits().
      ZUAR_E_LIMIT_MEMBER, memory:
        [zuarchive_error_limit zuarchive_error error condition]
        Refusing the archive: it exceeds `max_member` (uncompressed bytes of one member). See archive_limits().
      ZUAR_E_LIMIT_TOTAL, path:
        [zuarchive_error_limit zuarchive_error error condition]
        Refusing member "m/x.txt" of "a.bin": it exceeds `max_total` (uncompressed bytes of all members; of a tar in gzip, zstd or lz4, every byte it decodes to). See archive_limits().
      ZUAR_E_LIMIT_TOTAL, memory:
        [zuarchive_error_limit zuarchive_error error condition]
        Refusing the archive: it exceeds `max_total` (uncompressed bytes of all members; of a tar in gzip, zstd or lz4, every byte it decodes to). See archive_limits().
      ZUAR_E_LIMIT_RATIO, path:
        [zuarchive_error_limit zuarchive_error error condition]
        Refusing member "m/x.txt" of "a.bin": it exceeds `max_ratio` (uncompressed over compressed bytes of one member; of a tar in gzip, zstd or lz4, the bytes it decodes to over its own). See archive_limits().
      ZUAR_E_LIMIT_RATIO, memory:
        [zuarchive_error_limit zuarchive_error error condition]
        Refusing the archive: it exceeds `max_ratio` (uncompressed over compressed bytes of one member; of a tar in gzip, zstd or lz4, the bytes it decodes to over its own). See archive_limits().
      ZUAR_E_LIMIT_NAME, path:
        [zuarchive_error_limit zuarchive_error error condition]
        Refusing member "m/x.txt" of "a.bin": it exceeds `max_name` (bytes in one member name). See archive_limits().
      ZUAR_E_LIMIT_NAME, memory:
        [zuarchive_error_limit zuarchive_error error condition]
        Refusing the archive: it exceeds `max_name` (bytes in one member name). See archive_limits().
      ZUAR_E_SINK, path:
        [zuarchive_error error condition]
        zuarchive's C core refused with status ZUAR_E_SINK while reading "a.bin". This is a bug in zuarchive: please report it.
      ZUAR_E_SINK, memory:
        [zuarchive_error error condition]
        zuarchive's C core refused with status ZUAR_E_SINK while reading the archive. This is a bug in zuarchive: please report it.
      ZUAR_E_WRITE, path:
        [zuarchive_error error condition]
        Cannot write member "m/x.txt" of "a.bin".
      ZUAR_E_WRITE, memory:
        [zuarchive_error error condition]
        Cannot write the archive.
      ZUAR_E_PATH, path:
        [zuarchive_error_path zuarchive_error error condition]
        Refusing member "m/x.txt" of "a.bin": its name is not a safe relative path.
      ZUAR_E_PATH, memory:
        [zuarchive_error_path zuarchive_error error condition]
        Refusing the archive: its name is not a safe relative path.
      ZUAR_E_EXISTS, path:
        [zuarchive_error_path zuarchive_error error condition]
        Refusing to write member "m/x.txt" of "a.bin": something is already where it would go.
      ZUAR_E_EXISTS, memory:
        [zuarchive_error_path zuarchive_error error condition]
        Refusing to write the archive: something is already where it would go.
      ZUAR_E_UNWRITABLE, path:
        [zuarchive_error_format zuarchive_error error condition]
        Cannot write member "m/x.txt" of "a.bin" as a ZIP member.
      ZUAR_E_UNWRITABLE, memory:
        [zuarchive_error_format zuarchive_error error condition]
        Cannot write the archive as a ZIP member.
      ZUAR_E_COMPRESSED, path:
        [zuarchive_error_format zuarchive_error error condition]
        Cannot read "a.bin": it is compressed with bzip2, xz or compress, which zuarchive does not read (it reads a tar compressed with gzip, zstd or lz4). Decompress it first.
      ZUAR_E_COMPRESSED, memory:
        [zuarchive_error_format zuarchive_error error condition]
        Cannot read the archive: it is compressed with bzip2, xz or compress, which zuarchive does not read (it reads a tar compressed with gzip, zstd or lz4). Decompress it first.
      ZUAR_E_PRIVILEGE, path:
        [zuarchive_error_path zuarchive_error error condition]
        Cannot create the symbolic link member "m/x.txt" of "a.bin": this process may not create symbolic links (on Windows, that takes the SeCreateSymbolicLinkPrivilege privilege or Developer Mode). Extract with links = FALSE to refuse links instead.
      ZUAR_E_PRIVILEGE, memory:
        [zuarchive_error_path zuarchive_error error condition]
        Cannot create a symbolic link from the archive: this process may not create symbolic links (on Windows, that takes the SeCreateSymbolicLinkPrivilege privilege or Developer Mode). Extract with links = FALSE to refuse links instead.
      ZUAR_E_BUSY, path:
        [zuarchive_error error condition]
        zuarchive's C core refused with status ZUAR_E_BUSY while reading "a.bin". This is a bug in zuarchive: please report it.
      ZUAR_E_BUSY, memory:
        [zuarchive_error error condition]
        zuarchive's C core refused with status ZUAR_E_BUSY while reading the archive. This is a bug in zuarchive: please report it.

# archive_open() and archive_limits() word their refusals

    Code
      archive_open(1)
    Condition
      Error in `archive_open()`:
      ! `x` must be a path (a single non-empty string) or a raw vector.
    Code
      archive_open(NA_character_)
    Condition
      Error in `archive_open()`:
      ! `x` must be a path (a single non-empty string) or a raw vector.
    Code
      archive_open("")
    Condition
      Error in `archive_open()`:
      ! `x` must be a path (a single non-empty string) or a raw vector.
    Code
      archive_open(c("a", "b"))
    Condition
      Error in `archive_open()`:
      ! `x` must be a path (a single non-empty string) or a raw vector.
    Code
      archive_open("d")
    Condition
      Error in `archive_open()`:
      ! `x` names a directory, not a file: "d".
    Code
      archive_open("nothing.zip")
    Condition
      Error in `archive_open()`:
      ! No file at "nothing.zip".
    Code
      archive_open("t.bin")
    Condition
      Error in `archive_open()`:
      ! Cannot tell the archive format from the bytes: they start with no ZIP, tar or Compound File magic number. Give `format` if the archive is one of those.
    Code
      archive_open(charToRaw("not an archive at all, just text"))
    Condition
      Error in `archive_open()`:
      ! Cannot tell the archive format from the bytes: they start with no ZIP, tar or Compound File magic number. Give `format` if the archive is one of those.
    Code
      archive_open("a.zip", format = "rar")
    Condition
      Error in `archive_open()`:
      ! `format` must be NULL, "zip", "tar" or "cfb".
    Code
      archive_open("a.zip", format = "tar")
    Condition
      Error in `archive_open()`:
      ! `format` is "tar", but the bytes are a zip archive.
    Code
      archive_open(zip, format = "cfb")
    Condition
      Error in `archive_open()`:
      ! `format` is "cfb", but the bytes are a zip archive.
    Code
      archive_open(zip, limits = list())
    Condition
      Error in `archive_open()`:
      ! `limits` must be made by archive_limits().
    Code
      archive_limits(max_entries = 0)
    Condition
      Error in `structure()`:
      ! `max_entries` must be a single whole number from 1 to 2147483647.
    Code
      archive_limits(max_entries = NA)
    Condition
      Error in `structure()`:
      ! `max_entries` must be a single whole number from 1 to 2147483647.
    Code
      archive_limits(max_entries = Inf)
    Condition
      Error in `structure()`:
      ! `max_entries` must be a single whole number from 1 to 2147483647.
    Code
      archive_limits(max_member = -1)
    Condition
      Error in `structure()`:
      ! `max_member` must be a single whole number from 1 to 9007199254740992.
    Code
      archive_limits(max_name = 2^53)
    Condition
      Error in `structure()`:
      ! `max_name` must be a single whole number from 1 to 2147483647.
    Code
      archive_limits(max_total = "1")
    Condition
      Error in `structure()`:
      ! `max_total` must be a single whole number from 1 to 9007199254740992.
    Code
      archive_limits(max_ratio = c(1, 2))
    Condition
      Error in `structure()`:
      ! `max_ratio` must be a single number from 1 to 2147483647.

# the readers word their refusals, from a path and from memory

    Code
      archive_list(1)
    Condition
      Error in `archive_list()`:
      ! `z` must be a handle from archive_open().
    Code
      archive_read(z, NA_character_)
    Condition
      Error in `archive_read()`:
      ! `name` must be a single non-empty string: a member name.
    Code
      archive_read(z, c("a", "b"))
    Condition
      Error in `archive_read()`:
      ! `name` must be a single non-empty string: a member name.
    Code
      archive_read(z, "")
    Condition
      Error in `archive_read()`:
      ! `name` must be a single non-empty string: a member name.
    Code
      archive_read(z, "missing.txt")
    Condition
      Error in `archive_read()`:
      ! No member of "<wd>/a.zip" is named "missing.txt".
    Code
      archive_read(z, "a.txt", as = "chars")
    Condition
      Error in `archive_read()`:
      ! `as` must be "raw" or "text".
    Code
      archive_read(z, "nul.bin", as = "text")
    Condition
      Error in `archive_read()`:
      ! Member "nul.bin" holds a NUL byte, so it is not text; read it with as = "raw".
    Code
      archive_read(z, "latin.bin", as = "text")
    Condition
      Error in `archive_read()`:
      ! Member "latin.bin" is not UTF-8 text; read it with as = "raw".
    Code
      archive_stream(z, "a.txt", callback = 1)
    Condition
      Error in `archive_stream()`:
      ! `callback` must be a function.
    Code
      archive_stream(z, "a.txt", function(b) NULL, chunk_size = 0)
    Condition
      Error in `archive_stream()`:
      ! `chunk_size` must be a single whole number from 1 to 2147483647.
    Code
      archive_stream(z, "a.txt", function(b) NULL, chunk_size = Inf)
    Condition
      Error in `archive_stream()`:
      ! `chunk_size` must be a single whole number from 1 to 2147483647.
    Code
      archive_stream(z, "a.txt", function(b) NULL, chunk_size = 1.5)
    Condition
      Error in `archive_stream()`:
      ! `chunk_size` must be a single whole number from 1 to 2147483647.

---

    Code
      archive_list(1)
    Condition
      Error in `archive_list()`:
      ! `z` must be a handle from archive_open().
    Code
      archive_read(z, NA_character_)
    Condition
      Error in `archive_read()`:
      ! `name` must be a single non-empty string: a member name.
    Code
      archive_read(z, c("a", "b"))
    Condition
      Error in `archive_read()`:
      ! `name` must be a single non-empty string: a member name.
    Code
      archive_read(z, "")
    Condition
      Error in `archive_read()`:
      ! `name` must be a single non-empty string: a member name.
    Code
      archive_read(z, "missing.txt")
    Condition
      Error in `archive_read()`:
      ! No member of the archive is named "missing.txt".
    Code
      archive_read(z, "a.txt", as = "chars")
    Condition
      Error in `archive_read()`:
      ! `as` must be "raw" or "text".
    Code
      archive_read(z, "nul.bin", as = "text")
    Condition
      Error in `archive_read()`:
      ! Member "nul.bin" holds a NUL byte, so it is not text; read it with as = "raw".
    Code
      archive_read(z, "latin.bin", as = "text")
    Condition
      Error in `archive_read()`:
      ! Member "latin.bin" is not UTF-8 text; read it with as = "raw".
    Code
      archive_stream(z, "a.txt", callback = 1)
    Condition
      Error in `archive_stream()`:
      ! `callback` must be a function.
    Code
      archive_stream(z, "a.txt", function(b) NULL, chunk_size = 0)
    Condition
      Error in `archive_stream()`:
      ! `chunk_size` must be a single whole number from 1 to 2147483647.
    Code
      archive_stream(z, "a.txt", function(b) NULL, chunk_size = Inf)
    Condition
      Error in `archive_stream()`:
      ! `chunk_size` must be a single whole number from 1 to 2147483647.
    Code
      archive_stream(z, "a.txt", function(b) NULL, chunk_size = 1.5)
    Condition
      Error in `archive_stream()`:
      ! `chunk_size` must be a single whole number from 1 to 2147483647.

---

    Code
      archive_extract(cfb, "out")
    Condition
      Error in `archive_extract()`:
      ! Extracting Compound File archives is not supported yet: this version extracts ZIP and tar.

---

    Code
      archive_list(bad)
    Condition
      Error in `archive_list()`:
      ! The archive handle is not open: it was released, or restored by unserialize() or readRDS(). Open the archive again.

# archive_extract() words its refusals, from a path and from memory

    Code
      do.call(archive_extract, c(list(x, out), cases[[case]][[2L]]))
    Condition
      Error:
      ! `links` must be TRUE or FALSE: whether to write link members.

---

    Code
      do.call(archive_extract, c(list(x, out), cases[[case]][[2L]]))
    Condition
      Error:
      ! `links` must be TRUE or FALSE: whether to write link members.

---

    Code
      do.call(archive_extract, c(list(x, out), cases[[case]][[2L]]))
    Condition
      Error:
      ! No member of "<wd>/missing.zip" is named "b.txt".

---

    Code
      do.call(archive_extract, c(list(x, out), cases[[case]][[2L]]))
    Condition
      Error:
      ! No member of "the archive" is named "b.txt".

---

    Code
      do.call(archive_extract, c(list(x, out), cases[[case]][[2L]]))
    Condition
      Error:
      ! `members` must be NULL or a character vector of member names, with no NA or empty string.

---

    Code
      do.call(archive_extract, c(list(x, out), cases[[case]][[2L]]))
    Condition
      Error:
      ! `members` must be NULL or a character vector of member names, with no NA or empty string.

---

    Code
      do.call(archive_extract, c(list(x, out), cases[[case]][[2L]]))
    Condition
      Error:
      ! Refusing member "../a.txt": its name has a ".." component, so it could be written outside `exdir`.

---

    Code
      do.call(archive_extract, c(list(x, out), cases[[case]][[2L]]))
    Condition
      Error:
      ! Refusing member "../a.txt": its name has a ".." component, so it could be written outside `exdir`.

---

    Code
      do.call(archive_extract, c(list(x, out), cases[[case]][[2L]]))
    Condition
      Error:
      ! Refusing member "/a.txt": its name is an absolute path, so it could be written outside `exdir`.

---

    Code
      do.call(archive_extract, c(list(x, out), cases[[case]][[2L]]))
    Condition
      Error:
      ! Refusing member "/a.txt": its name is an absolute path, so it could be written outside `exdir`.

---

    Code
      do.call(archive_extract, c(list(x, out), cases[[case]][[2L]]))
    Condition
      Error:
      ! Refusing members "a/./b.txt" and "a/b.txt": both would be written to "a/b.txt".

---

    Code
      do.call(archive_extract, c(list(x, out), cases[[case]][[2L]]))
    Condition
      Error:
      ! Refusing members "a/./b.txt" and "a/b.txt": both would be written to "a/b.txt".

---

    Code
      do.call(archive_extract, c(list(x, out), cases[[case]][[2L]]))
    Condition
      Error:
      ! Refusing member "a": it is a file, and another member needs "a" as a directory.

---

    Code
      do.call(archive_extract, c(list(x, out), cases[[case]][[2L]]))
    Condition
      Error:
      ! Refusing member "a": it is a file, and another member needs "a" as a directory.

---

    Code
      archive_extract(zip_of(list(a.txt = charToRaw("new"))), ".")
    Condition
      Error in `archive_extract()`:
      ! Refusing to write member "a.txt" to "./a.txt": a file, directory or link is already there, or on the way there (a file system that ignores case folds two names into one).

---

    Code
      archive_extract(link, "out-link")
    Condition
      Error in `archive_extract()`:
      ! Refusing member "l": it is a symbolic link, and `links` is FALSE.

# archive_write() words its refusals

    Code
      archive_write(NA_character_, "a.txt")
    Condition
      Error in `archive_write()`:
      ! `path` must be a single non-empty string: where to write the archive.
    Code
      archive_write(c("x", "y"), "a.txt")
    Condition
      Error in `archive_write()`:
      ! `path` must be a single non-empty string: where to write the archive.
    Code
      archive_write("d", "a.txt")
    Condition
      Error in `archive_write()`:
      ! `path` names a directory, not a file: "d".
    Code
      archive_write("nowhere/out.zip", "a.txt")
    Condition
      Error in `archive_write()`:
      ! No directory to write "nowhere/out.zip" in.
    Code
      archive_write("out.zip", "a.txt", format = "rar")
    Condition
      Error in `archive_write()`:
      ! `format` must be "zip" or "tar".
    Code
      archive_write("out.zip", NA_character_)
    Condition
      Error in `archive_write()`:
      ! `files` must be a character vector of paths, with no NA or empty string.
    Code
      archive_write("out.zip", 1)
    Condition
      Error in `archive_write()`:
      ! `files` must be a character vector of paths, with no NA or empty string.
    Code
      archive_write("out.zip", "d")
    Condition
      Error in `archive_write()`:
      ! `files` names a directory, not a file: "d". List the files in it instead.
    Code
      archive_write("out.zip", "missing.txt")
    Condition
      Error in `archive_write()`:
      ! No file at "missing.txt".
    Code
      archive_write("out.zip", c("a.txt", "b.txt"), names = "a")
    Condition
      Error in `archive_write()`:
      ! `names` must be a character vector with one name per file (2).
    Code
      archive_write("out.zip", "a.txt", names = NA_character_)
    Condition
      Error in `archive_write()`:
      ! `names` must not hold NA or an empty string.
    Code
      archive_write("out.zip", c("a.txt", "b.txt"), names = c("x", "x"))
    Condition
      Error in `archive_write()`:
      ! Name "x" is given more than once: a member name must be unique.
    Code
      archive_write("out.zip", c("a.txt", "b.txt"), names = c("x", "x/y"))
    Condition
      Error in `archive_write()`:
      ! Name "x" is also the directory of another name: archive_extract() would refuse it.
    Code
      archive_write("out.zip", "a.txt", names = "../x")
    Condition
      Error in `archive_write()`:
      ! Name "../x" has a ".." component: archive_extract() would refuse it.
    Code
      archive_write("out.zip", "a.txt", names = "/x")
    Condition
      Error in `archive_write()`:
      ! Name "/x" is an absolute path: archive_extract() would refuse it.
    Code
      archive_write("out.zip", "a.txt", names = "x/")
    Condition
      Error in `archive_write()`:
      ! Name "x/" is not in its plain form; write it as "x".
    Code
      archive_write("out.zip", "a.txt", mtime = "now")
    Condition
      Error in `archive_write()`:
      ! `mtime` must be "fixed", "file" or a POSIXct of the members' times.
    Code
      archive_write("out.zip", "a.txt", mtime = 1)
    Condition
      Error in `archive_write()`:
      ! `mtime` must be "fixed", "file" or a POSIXct of the members' times.
    Code
      archive_write("out.zip", "a.txt", mtime = as.POSIXct(NA))
    Condition
      Error in `archive_write()`:
      ! `mtime` must not hold NA.
    Code
      archive_write("out.zip", "a.txt", mtime = as.POSIXct("1970-01-01", tz = "UTC"))
    Condition
      Error in `archive_write()`:
      ! `mtime` must lie from 1980-01-01 00:00:00 to 2107-12-31 23:59:58 UTC, the times a ZIP member's MS-DOS date and time can hold.
    Code
      archive_write("out.zip", "a.txt", mtime = as.POSIXct("2200-01-01", tz = "UTC"))
    Condition
      Error in `archive_write()`:
      ! `mtime` must lie from 1980-01-01 00:00:00 to 2107-12-31 23:59:58 UTC, the times a ZIP member's MS-DOS date and time can hold.
    Code
      archive_write("out.tar", "a.txt", format = "tar", mtime = as.POSIXct(
        "1960-01-01", tz = "UTC"))
    Condition
      Error in `archive_write()`:
      ! `mtime` must lie from 1970-01-01 00:00:00 to 2242-03-16 12:56:31 UTC, the times the 11 octal digits of a tar header hold.
    Code
      archive_write("out.zip", "a.txt", compression = NA)
    Condition
      Error in `archive_write()`:
      ! `compression` must be NULL, "deflate" or "stored".
    Code
      archive_write("out.zip", "a.txt", compression = "lzma")
    Condition
      Error in `archive_write()`:
      ! `compression` must be NULL, "deflate" or "stored".

