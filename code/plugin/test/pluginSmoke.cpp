#include "../module.h"
#include "requestfixture.h"

#include <exception>
#include <iostream>
#include <string>

using namespace std;

int main(int argc, char* argv[]) {
    if (argc != 2) {
        cerr << "Usage: pluginSmoke PATH_TO_PLUGIN\n";
        return 1;
    }
    try {
        HandlerResult result;
        {
            const auto module = Module::Load(argv[1]);
            result = module->Handle(ParsePluginRequest());
        }
        if (result.status != 200 || result.kind != HandlerResult::Kind::Text) {
            cerr << "Unexpected status or response kind: " << result.status << '\n';
            return 1;
        }
        //Module已经释放,响应仍由主程序持有
        cout << result.body;
        return 0;
    } catch (const exception& error) {
        cerr << error.what() << '\n';
        return 1;
    }
}
