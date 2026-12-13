#pragma once
#include <Data/Ptr.h>

// Resource system forward declarations

namespace Resources
{
typedef Ptr<class CResource> PResource;
typedef Ptr<class IResourceCreator> PResourceCreator;

template<typename T> class CResourceRef;

template<typename T> constexpr bool IsResourceRef = false;
template<typename T> constexpr bool IsResourceRef<CResourceRef<T>> = true;
}
