# Copyright (c) 2026 Magnominus
#
# SPDX-License-Identifier: GPL-2.0-or-later
# Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE.

# cmake -DDESCRIPTOR=app.cmake -DOUT=file [-DIN=template] -P describe.cmake: an emulator's app.cmake
# written into a template, or, without one, as shell lines (KEY='value') for the package scripts.
# (A script has no project to say it: older CMakes otherwise read if(... IN_LIST ...) the old way)
cmake_minimum_required(VERSION 3.16)
include(${DESCRIPTOR})
string(REPLACE "." "/" APP_JAVA_PATH ${APP_JAVA_PACKAGE})
list(JOIN APP_MIME ";" APP_MIME_LIST)
list(JOIN APP_BUILD_ARGS " " APP_BUILD_ARGS)
list(JOIN APP_LICENSES " " APP_LICENSES)
# What Android asks the player about before the app may use it
set(APP_SENSES "")
if(APP_MICROPHONE)
	string(APPEND APP_SENSES "    <uses-feature android:name=\"android.hardware.microphone\" android:required=\"false\" />\n    <uses-permission android:name=\"android.permission.RECORD_AUDIO\" />\n")
endif()
if(APP_CAMERA)
	string(APPEND APP_SENSES "    <uses-feature android:name=\"android.hardware.camera\" android:required=\"false\" />\n    <uses-feature android:name=\"android.hardware.camera.autofocus\" android:required=\"false\" />\n    <uses-permission android:name=\"android.permission.CAMERA\" />\n")
endif()
if(IN)
	configure_file(${IN} ${OUT} @ONLY)
else()
	set(lines "")
	foreach(key APP_ID APP_NAME APP_VERSION APP_BUILD_OPTION APP_BUILD_TARGET APP_BUILD_ARGS APP_LICENSES APP_JAVA_PACKAGE APP_JAVA_PATH APP_JAVA_CLASS)
		string(APPEND lines "${key}='${${key}}'\n")
	endforeach()
	file(WRITE ${OUT} "${lines}")
endif()
