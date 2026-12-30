#pragma once
#include <stdexcept>

inline void Check(bool condition, const char* message)
{
    if (!condition)
        throw std::runtime_error(message);
}

template<typename Function>
bool Throws(Function&& function)
{
    try
    {
        function();
    }
    catch (const std::exception&)
    {
        return true;
    }
    return false;
}
