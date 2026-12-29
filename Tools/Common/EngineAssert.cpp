#include <System/System.h>
#include <iostream>

// For engine sources built into the tools

namespace Sys
{

bool ReportAssertionFailure(const char* pExpression, std::string_view Message, const char* pFile, int Line, const char* pFunc)
{
	std::cerr << "{}({}): assertion failed: {} {}\n"_format(pFile, Line, pExpression, Message);
	return true;
}
//---------------------------------------------------------------------

}
