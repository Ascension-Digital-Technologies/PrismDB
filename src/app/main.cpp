#include "cli/shell.hpp"
#include "core/database.hpp"
#include <iostream>
int main(int argc,char** argv){ try{ const char* path=argc>1?argv[1]:"data/default"; prism::Database db(path); db.open(); prism::Shell shell(db); return shell.run(); } catch(const std::exception& e){ std::cerr<<"fatal: "<<e.what()<<'\n'; return 1; }}
