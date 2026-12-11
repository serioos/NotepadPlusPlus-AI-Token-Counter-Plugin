# Downloads and SHA-256 verifies OpenAI's official tiktoken BPE vocabulary files.
# Usage: cmake -DOUTPUT_DIR=<path> -P cmake/download_encodings.cmake

if(NOT DEFINED OUTPUT_DIR)
    message(FATAL_ERROR "OUTPUT_DIR must be specified")
endif()

file(MAKE_DIRECTORY "${OUTPUT_DIR}")

function(download_encoding filename url expected_sha256)
    set(dest "${OUTPUT_DIR}/${filename}")
    if(EXISTS "${dest}")
        file(SHA256 "${dest}" actual_sha256)
        if("${actual_sha256}" STREQUAL "${expected_sha256}")
            message(STATUS "Verified cached ${filename}")
            return()
        endif()
    endif()

    message(STATUS "Downloading ${filename} from ${url}...")
    file(DOWNLOAD "${url}" "${dest}"
        EXPECTED_HASH "SHA256=${expected_sha256}"
        SHOW_PROGRESS
        STATUS dl_status
    )
    list(GET dl_status 0 status_code)
    list(GET dl_status 1 status_msg)
    if(NOT status_code EQUAL 0)
        file(REMOVE "${dest}")
        message(FATAL_ERROR "Failed to download ${filename}: ${status_msg}")
    endif()
    message(STATUS "Successfully downloaded and verified ${filename}")
endfunction()

download_encoding(
    "o200k_base.tiktoken"
    "https://openaipublic.blob.core.windows.net/encodings/o200k_base.tiktoken"
    "446a9538cb6c348e3516120d7c08b09f57c36495e2acfffe59a5bf8b0cfb1a2d"
)

download_encoding(
    "cl100k_base.tiktoken"
    "https://openaipublic.blob.core.windows.net/encodings/cl100k_base.tiktoken"
    "223921b76ee99bde995b7ff738513eef100fb51d18c93597a113bcffe865b2a7"
)
