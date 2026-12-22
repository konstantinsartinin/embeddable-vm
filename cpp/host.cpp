// Stand-in for the client process, driven over stdin by csharp/Test.cs.
// Loads a file as module 0 and prints its address. Then, per line "nonce outCap program" (hex): "ok hash emitted...".
#include "vm.h"

#include <algorithm>
#include <fstream>
#include <iostream>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>

int main(int argc, char** argv)
{
	if (argc != 2) { std::cerr << "usage: host <image>\n"; return 2; }
	std::ifstream file(argv[1], std::ios::binary);
	if (!file) { std::cerr << "cannot open " << argv[1] << "\n"; return 2; }
	const std::vector<char> image((std::istreambuf_iterator<char>(file)), {});
	const uint64_t bases[] = { reinterpret_cast<uint64_t>(image.data()) };
	std::cout << std::hex << bases[0] << std::endl;

	std::vector<uint64_t> out(Vm::kMaxEmit);
	for (std::string line; std::getline(std::cin, line);)
	{
		std::istringstream in(line);
		uint64_t nonce = 0; uint32_t cap = 0; std::string hex;
		in >> std::hex >> nonce >> cap >> hex;
		std::vector<uint8_t> code;
		for (size_t i = 0; i + 1 < hex.size(); i += 2)
			code.push_back(static_cast<uint8_t>(std::stoul(hex.substr(i, 2), nullptr, 16)));

		const auto r = Vm::Run(code.data(), code.size(), nonce, bases, 1, out.data(), std::min(cap, Vm::kMaxEmit));
		std::cout << r.ok << ' ' << r.hash;
		for (uint32_t i = 0; i < r.emitted; ++i) std::cout << ' ' << out[i];
		std::cout << std::endl;
	}
}
