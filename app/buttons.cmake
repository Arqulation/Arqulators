# The buttons' and sticks' names and the order they're listed in, for app/app.cmake and unified/app.cmake: the
# defaults, and what an emulator's lists leave out.
macro(arqulators_buttons)
	set(sticks_named "Left Stick Up" "Left Stick Down" "Left Stick Left" "Left Stick Right"
		"Right Stick Up" "Right Stick Down" "Right Stick Left" "Right Stick Right")
	if(NOT APP_BUTTON_NAMES)
		set(APP_BUTTON_NAMES B "Turbo B" Select Start Up Down Left Right A "Turbo A" L R L2 R2 L3 R3)
	endif()
	list(LENGTH APP_BUTTON_NAMES named)
	if(named EQUAL 16)
		list(APPEND APP_BUTTON_NAMES ${sticks_named})
	elseif(NOT named EQUAL 24)
		message(FATAL_ERROR "APP_BUTTON_NAMES has ${named} names, not 16 or 24 (- for a button the core doesn't use)")
	endif()
	# The face buttons and shoulders first, then the turbo buttons and extra shoulders. Those an emulator leaves
	# out come last: they show only if they have names.
	if(NOT APP_BUTTON_ORDER)
		set(APP_BUTTON_ORDER 8 0 10 11 3 2 4 5 6 7 9 1)
	endif()
	foreach(button RANGE 15)
		if(NOT button IN_LIST APP_BUTTON_ORDER)
			list(APPEND APP_BUTTON_ORDER ${button})
		endif()
	endforeach()
endmacro()
