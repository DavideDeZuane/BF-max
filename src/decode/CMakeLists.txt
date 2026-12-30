# Copyright Amazon.com, Inc. or its affiliates. All Rights Reserved.
# SPDX-License-Identifier: Apache-2.0"

FILE(GLOB HEADERS ${CMAKE_CURRENT_LIST_DIR}/*.h)
target_sources(${PROJECT_NAME}
  PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/decode.c
    ${HEADERS}
)


##########################################################################################
# DECODER SOURCE FILE SELECTION 
##########################################################################################
# NOTE: no decoder builds an AVX512 source file (decode_avx512.c,
# decode_bfmax_avx512.c): the hand-written decoder code uses at most AVX2.

# BFmax decoder: algorithm + portable kernels (+ AVX2 kernels on x86-64),
# selected at run time like BGF (see decode_bfmax_internal.h)
if(DECODER STREQUAL "BFMAX")
  target_sources(${PROJECT_NAME}
    PRIVATE
      ${CMAKE_CURRENT_LIST_DIR}/decode_bfmax.c
      ${CMAKE_CURRENT_LIST_DIR}/decode_bfmax_portable.c
  )
  if(X86_64)
    target_sources(${PROJECT_NAME}
      PRIVATE
        ${CMAKE_CURRENT_LIST_DIR}/decode_bfmax_avx2.c
    )
  endif()

# Hybrid decoder
elseif(DECODER STREQUAL "HYBRID")
  target_sources(${PROJECT_NAME}
    PRIVATE
      ${CMAKE_CURRENT_LIST_DIR}/decode_hybrid_avx2.c
      ${CMAKE_CURRENT_LIST_DIR}/decode_portable.c
      ${CMAKE_CURRENT_LIST_DIR}/decode_avx2.c
  )

# OOP decoder
elseif(DECODER STREQUAL "OOP")
  target_sources(${PROJECT_NAME}
    PRIVATE
      ${CMAKE_CURRENT_LIST_DIR}/decode_oop_avx2.c
      ${CMAKE_CURRENT_LIST_DIR}/decode_portable.c
  )
  if(X86_64)
    target_sources(${PROJECT_NAME}
      PRIVATE
        ${CMAKE_CURRENT_LIST_DIR}/decode_avx2.c
    )
  endif()

# EXOTIC decoder
elseif(DECODER STREQUAL "EXOTIC")
  target_sources(${PROJECT_NAME}
    PRIVATE
      ${CMAKE_CURRENT_LIST_DIR}/decode_exotic_avx2.c
      ${CMAKE_CURRENT_LIST_DIR}/decode_portable.c
  )
  if(X86_64)
    target_sources(${PROJECT_NAME}
      PRIVATE
        ${CMAKE_CURRENT_LIST_DIR}/decode_avx2.c
    )
  endif()

# BGF Decoder
elseif(DECODER STREQUAL "BGF")
  target_sources(${PROJECT_NAME}
    PRIVATE
      ${CMAKE_CURRENT_LIST_DIR}/decode_portable.c
  )
  if(X86_64)
    target_sources(${PROJECT_NAME}
      PRIVATE
        ${CMAKE_CURRENT_LIST_DIR}/decode_avx2.c
    )
  endif()

# PICKYFIX Decoder
elseif(DECODER STREQUAL "PICKYFIX")
  target_sources(${PROJECT_NAME}
    PRIVATE
     ${CMAKE_CURRENT_LIST_DIR}/decode_pickyfix_avx2.c
      ${CMAKE_CURRENT_LIST_DIR}/decode_portable.c
  )
  if(X86_64)
    target_sources(${PROJECT_NAME}
      PRIVATE
        ${CMAKE_CURRENT_LIST_DIR}/decode_avx2.c
    )
  endif()

# BIKEFLIP Decoder
elseif(DECODER STREQUAL "BIKEFLIP")
  target_sources(${PROJECT_NAME}
    PRIVATE
     ${CMAKE_CURRENT_LIST_DIR}/decode_bikeflip_avx2.c
      ${CMAKE_CURRENT_LIST_DIR}/decode_portable.c
  )
  if(X86_64)
    target_sources(${PROJECT_NAME}
      PRIVATE
        ${CMAKE_CURRENT_LIST_DIR}/decode_avx2.c
    )
  endif()
endif()