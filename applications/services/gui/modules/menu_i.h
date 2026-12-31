#pragma once
#include "menu.h"

// Internal launcher optimization; does not change the menu style plugin ABI.
Menu* menu_alloc_sized(size_t capacity);
