// formats/tiano.hpp -- the compression of the UEFI specification ("EFI compression") and the variant of Intel's Tiano.
//
// LZ77 with Huffman codes, in blocks that each bring their own code lengths, as in LHA's -lh5-. Eight bytes come first: the size of the
// compressed data behind them and the size of the output. The two differ only in how many bits say the number of position codes: 4 in the
// specification's (a window of 8 KB), 5 in Tiano's (512 KB). Nothing in the data says which it is.
#pragma once

#include "core/bytes.hpp"

namespace cb::formats::tiano {

enum class Variant { Efi, Tiano };

// The data decompressed. FormatError when it is not such a stream, TruncatedError when it ends early.
Bytes decompress(ByteView src, Variant variant);

// The same for data that does not say its variant: the one that decompresses without an error and reads all of the stream, the
// specification's first.
Bytes decompress(ByteView src);

}  // namespace cb::formats::tiano
