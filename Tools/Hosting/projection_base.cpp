// Export a read-only projection from the offline handoff checkpoint. Never starts the clock.
#include "ssw/economy.hpp"
#include <fstream>
#include <iostream>

int main(int argc, char** argv) {
    if (argc != 4) return 2;
    ssw::World world(ssw::Catalog::load(argv[1]));
    if (!world.load_checkpoint(argv[2])) return 3;
    const auto projection = world.execute({{"action", "npc_projection"}});
    std::ofstream out(argv[3], std::ios::binary | std::ios::trunc);
    out << projection.dump();
    out.close();
    if (!out) return 4;
    std::cout << "Projection revision " << projection.at("revision") << '\n';
}
