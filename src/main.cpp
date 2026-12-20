// Program entry point.
//
// main() only creates the Application and runs it. Any error anywhere in the
// program is thrown as an exception and caught here, so failures print one
// clear message instead of crashing. See docs/architecture.md for the flow.
#include "Application.hpp"

#include <cstdlib>
#include <exception>
#include <iostream>

int main()
{
    try
    {
        // Constructing the Application opens the window and sets up Vulkan.
        // run() returns when the window closes or the game asks to quit.
        // Leaving this scope destroys everything in the reverse order.
        Application app;
        app.run();
    }
    catch (const std::exception &e)
    {
        std::cerr << e.what() << '\n';
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
