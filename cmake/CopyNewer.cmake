# フォルダ SOURCE の中のファイルを、フォルダ DEST に写す (cmake -DSOURCE=… -DDEST=… [-DEXCLUDE=正規表現] -P CopyNewer.cmake)
#
# DEST に無いか、SOURCE のほうが新しいものだけを写す (時刻も写すので、次からは SOURCE を書き換えるまで写さない)。
# DEST だけにあるもの・DEST のほうで書き換えたもの (SOURCE より新しいもの) はそのまま残す。

file(GLOB_RECURSE files RELATIVE "${SOURCE}" "${SOURCE}/*")
if(EXCLUDE)
	list(FILTER files EXCLUDE REGEX "${EXCLUDE}")
endif()
foreach(file IN LISTS files)
	set(from "${SOURCE}/${file}")
	set(to "${DEST}/${file}")
	# (IS_NEWER_THAN は、時刻が同じときも真)
	if(EXISTS "${to}" AND "${to}" IS_NEWER_THAN "${from}")
		continue()
	endif()
	get_filename_component(folder "${to}" DIRECTORY)
	file(COPY "${from}" DESTINATION "${folder}")
	message(STATUS "${to}")
endforeach()
