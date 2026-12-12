#pragma once

#include <type_traits>

template <typename T>
concept AllSysdepTraits = requires {
	typename std::bool_constant<T::usesRtNetlink>;
	// See the documentation of sys_clone().
	typename std::bool_constant<T::cloneClearsTid>;
};
