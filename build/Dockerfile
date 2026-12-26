# The build's tools. Alpine: musl, so the programs are static and run on any arm64 Linux.
FROM alpine:3.22
RUN apk add --no-cache bash build-base cmake linux-headers perl curl xz file nodejs npm python3 mbedtls-dev mbedtls-static zlib-dev zlib-static \
    libjpeg-turbo-dev libjpeg-turbo-static libpng-dev libpng-static libwebp-dev libwebp-static
