#include <hwinfo/cpu.h>
#include <hwinfo/gpu.h>
#include <hwinfo/ram.h>

#include <iostream>
#include <string>
#include <string_view>

namespace {
std::string single_line(std::string_view value) {
	std::string result(value);
	for (char& character : result) {
		if (static_cast<unsigned char>(character) < 32 || character == 127) {
			character = ' ';
		}
	}
	return result;
}
}

int main() {
	std::cout << "7ZLAF-HWINFO/1\n"
			  << "Provider: lfreist/hwinfo 2.0.0 (1a77a8088919b98b417ab3ffd0ac5d0eb3a6ba96)\n"
			  << "GPU query: OS-only; no vendor compute runtimes or sensors loaded\n";
	if (auto cpus = hwinfo::cpus()) {
		for (const auto& cpu : *cpus) {
			std::cout << "CPU: " << single_line(cpu.model) << " | cores: " << cpu.physical_cores
					  << " | logical: " << cpu.logical_cores << '\n';
		}
	} else {
		std::cerr << "CPU query failed: " << cpus.error().message() << '\n';
	}
	if (auto memory = hwinfo::memory()) {
		std::cout << "RAM: " << memory->total.to(hwinfo::ByteUnit::GiB) << " GiB\n";
	} else {
		std::cerr << "Memory query failed: " << memory.error().message() << '\n';
	}
	auto gpus = hwinfo::gpus(hwinfo::GpuQuery::os_only());
	if (!gpus) {
		std::cerr << "GPU query failed: " << gpus.error().message() << '\n';
		return 2;
	}
	if (gpus->empty()) {
		std::cerr << "No GPUs exposed to the bundled hardware library (sandbox/VM restrictions may apply).\n";
		return 2;
	}
	for (const auto& gpu : *gpus) {
		std::cout << "GPU: " << single_line(hwinfo::to_string(gpu)) << " | type: " << hwinfo::to_string(gpu.type);
		if (gpu.driver) std::cout << " | driver: " << single_line(*gpu.driver);
		if (gpu.driver_version) std::cout << " | version: " << single_line(*gpu.driver_version);
		if (gpu.dedicated_memory) std::cout << " | dedicated VRAM: " << gpu.dedicated_memory->to(hwinfo::ByteUnit::GiB) << " GiB";
		std::cout << '\n';
	}
	return 0;
}
