# Installs the build into a scratch prefix and runs the installed programs
# from there, as a user would: the CLI on the installed rules, the app's
# --version, and the files the desktop needs.
#   cmake -DBUILD=<build dir> -DPREFIX=<scratch prefix> -DQT=ON|OFF
#         -DBINDIR=bin -DDATADIR=share -DDOCDIR=share/doc/retiretier -P install_smoke.cmake
# (the install directories relative to the prefix, from GNUInstallDirs)
file(REMOVE_RECURSE "${PREFIX}")
execute_process(COMMAND "${CMAKE_COMMAND}" --install "${BUILD}" --prefix "${PREFIX}" RESULT_VARIABLE r OUTPUT_QUIET)
if(NOT r EQUAL 0)
  message(FATAL_ERROR "install failed: ${r}")
endif()

set(data "${PREFIX}/${DATADIR}/retiretier")
set(bin "${PREFIX}/${BINDIR}")
foreach(f
    "${bin}/retiretier-cli"
    "${data}/rules/us-federal/2026.json"
    "${data}/rules/us-wi/2026.json"
    "${data}/rules/schema/rules.schema.json"
    "${data}/data/returns/us-annual.json"
    "${PREFIX}/${DOCDIR}/LICENSE"
    "${PREFIX}/${DOCDIR}/docs/plan-format.md"
    "${PREFIX}/${DOCDIR}/docs/example-plan.json")
  if(NOT EXISTS "${f}")
    message(FATAL_ERROR "not installed: ${f}")
  endif()
endforeach()

# The installed CLI runs a plan and a stress test on the installed data.
execute_process(COMMAND "${bin}/retiretier-cli" plan "${data}/rules" "${PREFIX}/${DOCDIR}/docs/example-plan.json"
  RESULT_VARIABLE r OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT r EQUAL 0)
  message(FATAL_ERROR "installed retiretier-cli plan failed (${r}): ${err}")
endif()
execute_process(COMMAND "${bin}/retiretier-cli" stress "${data}/rules" "${data}/data/returns/us-annual.json"
  "${PREFIX}/${DOCDIR}/docs/example-stress.json" --stocks 0.6 --inflation 0.025
  RESULT_VARIABLE r OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT r EQUAL 0 OR NOT out MATCHES "69 historical runs")
  message(FATAL_ERROR "installed retiretier-cli stress failed (${r}): ${err}${out}")
endif()

if(QT)
  foreach(f
      "${bin}/retiretier"
      "${PREFIX}/${DATADIR}/applications/retiretier.desktop"
      "${PREFIX}/${DATADIR}/icons/hicolor/scalable/apps/retiretier.svg")
    if(NOT EXISTS "${f}")
      message(FATAL_ERROR "not installed: ${f}")
    endif()
  endforeach()
  execute_process(COMMAND "${bin}/retiretier" --version RESULT_VARIABLE r OUTPUT_VARIABLE out ERROR_VARIABLE err)
  if(NOT r EQUAL 0 OR NOT out MATCHES "RetireTier")
    message(FATAL_ERROR "installed retiretier --version failed (${r}): ${err}${out}")
  endif()
endif()
message(STATUS "installed and ran from ${PREFIX}")
