#include "sha1.h"

#include <cstdint>

namespace gui::devtools
{

namespace
{
	uint32_t rotl(uint32_t x, int n)
	{
		return (x << n) | (x >> (32 - n));
	}

	// One 64-byte block into the state (FIPS 180-4, section 6.1.2).
	void sha1Block(uint32_t h[5], const unsigned char* block)
	{
		uint32_t w[80];
		for (int i = 0; i < 16; ++i)
			w[i] = (uint32_t(block[i * 4]) << 24) | (uint32_t(block[i * 4 + 1]) << 16) |
				(uint32_t(block[i * 4 + 2]) << 8) | uint32_t(block[i * 4 + 3]);
		for (int i = 16; i < 80; ++i)
			w[i] = rotl(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);

		uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
		for (int i = 0; i < 80; ++i)
		{
			uint32_t f, k;
			if (i < 20)
			{
				f = (b & c) | (~b & d);
				k = 0x5a827999;
			}
			else if (i < 40)
			{
				f = b ^ c ^ d;
				k = 0x6ed9eba1;
			}
			else if (i < 60)
			{
				f = (b & c) | (b & d) | (c & d);
				k = 0x8f1bbcdc;
			}
			else
			{
				f = b ^ c ^ d;
				k = 0xca62c1d6;
			}
			const uint32_t t = rotl(a, 5) + f + e + k + w[i];
			e = d;
			d = c;
			c = rotl(b, 30);
			b = a;
			a = t;
		}
		h[0] += a;
		h[1] += b;
		h[2] += c;
		h[3] += d;
		h[4] += e;
	}
}

std::string sha1(const std::string& data)
{
	uint32_t h[5] = { 0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476, 0xc3d2e1f0 };

	const size_t whole = data.size() / 64 * 64;
	const unsigned char* bytes = reinterpret_cast<const unsigned char*>(data.data());
	for (size_t i = 0; i < whole; i += 64)
		sha1Block(h, bytes + i);

	// the rest, 0x80, zeros, and the length in bits: one or two blocks
	unsigned char tail[128] = {};
	const size_t rest = data.size() - whole;
	for (size_t i = 0; i < rest; ++i)
		tail[i] = bytes[whole + i];
	tail[rest] = 0x80;
	const size_t tailSize = rest < 56 ? 64 : 128;
	const uint64_t bits = uint64_t(data.size()) * 8;
	for (int i = 0; i < 8; ++i)
		tail[tailSize - 1 - size_t(i)] = static_cast<unsigned char>(bits >> (8 * i));
	sha1Block(h, tail);
	if (tailSize == 128)
		sha1Block(h, tail + 64);

	std::string digest(20, '\0');
	for (size_t i = 0; i < 20; ++i)
		digest[i] = static_cast<char>(h[i / 4] >> (24 - 8 * (i % 4)));
	return digest;
}

}
