/*
**
** Copyright 2011, The Android Open Source Project
**
** Redistribution and use in source and binary forms, with or without
** modification, are permitted provided that the following conditions are met:
**     * Redistributions of source code must retain the above copyright
**       notice, this list of conditions and the following disclaimer.
**     * Redistributions in binary form must reproduce the above copyright
**       notice, this list of conditions and the following disclaimer in the
**       documentation and/or other materials provided with the distribution.
**     * Neither the name of The Android Open Source Project nor the names of
**       its contributors may be used to endorse or promote products derived
**       from this software without specific prior written permission.
**
** THIS SOFTWARE IS PROVIDED BY The Android Open Source Project ``AS IS'' AND
** ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
** IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
** ARE DISCLAIMED. IN NO EVENT SHALL The Android Open Source Project BE LIABLE
** FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
** DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
** SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
** CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
** LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY
** OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH
** DAMAGE.
** Changes from Qualcomm Technologies, Inc. are provided under the following license:
** Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
** SPDX-License-Identifier: BSD-3-Clause-Clear.
*/


#include <errno.h>
#include <unistd.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <signal.h>
#include <fcntl.h>
#include <time.h>
#include <expat.h>
#include "inc/harry_pal_main.h"
#include "inc/harry_pal_common.h"

#define MAX_PLAYBACK_DEVICES 4

static int streamClose = 0;

PlatformAudioDevices platform_device;

typedef struct {
    char AudioDeviceId[MAX_ADDRESS_LEN];
    FILE *file;
    float volume;
    Spatialization value;
    VehicleDataType vehicledatatype;
    const char* vehicle_id;
} PlaybackData;

void stream_close(int sig)
{
    /* allow the stream to be closed gracefully */
    signal(sig, SIG_IGN);
    streamClose = 1;
}

Spatialization stringToEnum(const char *str) {
    if (strcmp(str, "FC") == 0) {
        return FrontCenter;
    } else if (strcmp(str, "FL") == 0) {
        return FrontLeft;
    } else if (strcmp(str, "FR") == 0) {
        return FrontRight;
    } else if (strcmp(str, "C") == 0) {
        return Center;
    } else if (strcmp(str, "RC") == 0) {
        return Rear;
    } else if (strcmp(str, "RL") == 0) {
        return RearLeft;
    } else if (strcmp(str, "RR") == 0) {
        return RearRight;
    } else if (strcmp(str, "R") == 0) {
        return Right;
    } else if (strcmp(str, "L") == 0) {
        return Left;
    }
    else {
       return Center;
    }
}

void sample_write(PlatformAudioDevices *platform_device,FILE *file, long data_pointer,int iter,uint32_t data_chunk_size)
{
    char *buffer = NULL;
    uint32_t size,bytes,period_count,bytes_played = 0;
    size_t num_read;
    int32_t written;
    int fb = 0;

    fprintf(stdout, "Enabling write\n");
    place_markers("kpi_value HarPalTest start playback");

    size = buffer_size_bytes(platform_device);
    fprintf(stdout, "size = %d\n",size);
    buffer = malloc(size);
    if (buffer != NULL) {
        memset(buffer, 0 , size);
    } else {
        printf("Unable to allocate %d size\n", size);
        fclose(file);
        return;
    }
    period_count = (platform_device->device_id == HAR_PAL_DEVICE_OUT_SPEAKER_WS) ? DB_Period_Count : LL_Period_Count;
    bytes = size/period_count;
    fprintf(stdout, "bytes = %d\n",bytes);
    playback_rate(platform_device);

    /* catch ctrl-c to shutdown cleanly */
    signal(SIGINT, stream_close);

    for (int i = 0; i < iter; i++) {
        fprintf(stdout, "iteration=%d\n",i);
        bytes_played = 0;
        fseek(file, data_pointer, SEEK_SET); // Seek to PCM data

        do {
            uint32_t to_read = (bytes_played + bytes > data_chunk_size) ?
                                        data_chunk_size - bytes_played : bytes;

            num_read = fread(buffer, 1, to_read, file);
            if (num_read > 0) {
                written = try_play_bytes(platform_device, buffer, num_read);
                bytes_played += num_read;

                if (fb <= 1) {
                    place_markers("kpi_value HARPALTEST first byte success");
                    fb++;
                }

                if (written < 0) {
                    fprintf(stdout, "Write Failed\n");
                    break;
                } else if (written != num_read) {
                    fprintf(stdout, "Partial write: expected %zu, wrote %d\n", num_read, written);
                }
            }
        } while (!streamClose && bytes_played < data_chunk_size);
        fseek(file,data_pointer,SEEK_SET);
    }

    free(buffer);
    place_markers("kpi_value HarPalTest done playing");
    fprintf(stdout, "Done Playing.\n");
}

/*Records audio from MIC_LAGVM2 and writes a timestamped WAV file.
 *The WAV header reflects the actual sample_rate, channels, and format
 *from mic_dev; dur is the capture duration in seconds.
 */
void sample_capture(PlatformAudioDevices *mic_dev, int dur)
{
    char filename[256];
    time_t now = time(NULL);
    struct tm *t = localtime(&now);
    strftime(filename, sizeof(filename),
             "/data/vendor/mic_lagvm2_capture_%Y%m%d_%H%M%S.wav", t);

    FILE *f = fopen(filename, "wb");
    if (!f) {
        fprintf(stderr, "sample_capture: failed to create %s\n", filename);
        return;
    }

    uint32_t sample_rate      = mic_dev->sample_rate;
    uint16_t channels         = (uint16_t)mic_dev->channels;
    uint16_t bits_per_sample  = (uint16_t)mic_dev->format;
    uint32_t bytes_per_sample = bits_per_sample / 8;
    uint32_t total_bytes      = sample_rate * channels * bytes_per_sample * (uint32_t)dur;

    /* RIFF/WAVE header — sizes filled after recording */
    uint32_t zero = 0;
    uint32_t riff_id  = ID_RIFF;
    uint32_t wave_id  = ID_WAVE;
    uint32_t fmt_id   = ID_FMT;
    uint32_t data_id  = ID_DATA;
    uint32_t fmt_sz   = 16;
    uint16_t pcm_fmt  = 1; /* PCM */
    uint32_t byte_rate    = sample_rate * channels * bytes_per_sample;
    uint16_t block_align  = (uint16_t)(channels * bytes_per_sample);

    fwrite(&riff_id,       4, 1, f);
    fwrite(&zero,          4, 1, f); /* riff_sz placeholder — offset 4  */
    fwrite(&wave_id,       4, 1, f);
    fwrite(&fmt_id,        4, 1, f);
    fwrite(&fmt_sz,        4, 1, f);
    fwrite(&pcm_fmt,       2, 1, f);
    fwrite(&channels,      2, 1, f);
    fwrite(&sample_rate,   4, 1, f);
    fwrite(&byte_rate,     4, 1, f);
    fwrite(&block_align,   2, 1, f);
    fwrite(&bits_per_sample, 2, 1, f);
    fwrite(&data_id,       4, 1, f);
    fwrite(&zero,          4, 1, f); /* data_sz placeholder — offset 40 */

    uint32_t buf_size = capture_buffer_size_bytes(mic_dev);
    if (buf_size == 0) {
        fprintf(stderr, "sample_capture: invalid buffer size\n");
        fclose(f);
        return;
    }
    uint8_t *buffer = malloc(buf_size);
    if (!buffer) {
        fprintf(stderr, "sample_capture: failed to allocate %u bytes\n", buf_size);
        fclose(f);
        return;
    }

    fprintf(stdout, "Capturing %d s — sr=%u ch=%u bits=%u -> %s\n",
            dur, sample_rate, channels, bits_per_sample, filename);
    place_markers("kpi_value HarPalTest start capture");

    signal(SIGINT, stream_close);

    uint32_t bytes_captured = 0;
    while (!streamClose && bytes_captured < total_bytes) {
        uint32_t to_read = (bytes_captured + buf_size > total_bytes)
                            ? total_bytes - bytes_captured : buf_size;
        ssize_t got = try_read_bytes(mic_dev, buffer, (int)to_read);
        if (got <= 0) {
            fprintf(stderr, "sample_capture: read failed (%zd)\n", got);
            break;
        }
        fwrite(buffer, (size_t)got, 1, f);
        bytes_captured += (uint32_t)got;
    }

    free(buffer);

    /* Update RIFF and data chunk sizes */
    uint32_t data_sz = bytes_captured;
    uint32_t riff_sz = 36 + data_sz;
    fseek(f, 4,  SEEK_SET);
    fwrite(&riff_sz, 4, 1, f);
    fseek(f, 40, SEEK_SET);
    fwrite(&data_sz, 4, 1, f);

    fclose(f);
    place_markers("kpi_value HarPalTest done capture");
    fprintf(stdout, "Captured %u bytes to %s\n", bytes_captured, filename);
}

void *setParameter_multithread(void *args) {
    PlaybackData *data = (PlaybackData *)args;

    PlatformAudioDevices plat_device = get_audio_device(data->AudioDeviceId);
    fprintf(stdout, "platform_device.AudioDeviceId = %d, channels = %d\n",
            plat_device.device_id, plat_device.channels);
    for(int i=0;i<200;i++){
        if(streamClose)
            break;
        set_volume(&plat_device,data->volume);
        set_spatialization(&plat_device, data->value);

        if (plat_device.device_id >= HAR_PAL_DEVICE_OUT_SPEAKER_WS ||
                        plat_device.device_id <= HAR_PAL_DEVICE_OUT_SPEAKER_ROAD_ADAS) {
            set_custom_parameter(data->vehicle_id, data->vehicledatatype);
        }
        usleep(1000);
    }
    fprintf(stdout,"Exit setParameter_multithread()\n");
    pthread_exit(NULL);
}

void set_custom_parameter_mt(){
    pthread_t thread;
    PlaybackData *pbData = malloc(sizeof(PlaybackData));
    if (!pbData) {
        fprintf(stderr, "Memory allocation failed\n");
        return;
    }

    VehicleDataType vehicledatatype1;
    strlcpy(pbData->AudioDeviceId, "ROAD-ADAS", MAX_ADDRESS_LEN);
    pbData->volume = 0;
    pbData->value = FrontCenter;

    strlcpy(vehicledatatype1.key, "CYBER_MASTER_MUTE", MAX_ADDRESS_LEN);
    vehicledatatype1.value.integer_data = 0;

    pbData->vehicledatatype = vehicledatatype1;
    pbData->vehicle_id = "AUDIO_PARAM_ID_MUTE";

    if (pthread_create(&thread, NULL, setParameter_multithread, pbData) != 0) {
        fprintf(stderr, "Failed to create thread\n");
        free(pbData);
        return;
    }

    // Wait for the thread to complete
    pthread_join(thread, NULL);
}

void *playback_multithread(void *args) {
    PlaybackData *data = (PlaybackData *)args;
    char *buffer = NULL;
    uint32_t size,bytes,period_count;
    size_t num_read;
    int32_t written;
    float getvol = -3100.0;

    PlatformAudioDevices plat_device = get_audio_device(data->AudioDeviceId);
    fprintf(stdout, "platform_device.AudioDeviceId = %d, channels = %d\n",
            plat_device.device_id, plat_device.channels);
    set_volume(&plat_device,data->volume);
    getvol = get_volume(&plat_device);
    fprintf(stdout, "\n get_volume  return : %f \n", getvol);
    set_spatialization(&plat_device, data->value);
    // Check the device ID before calling set_custom_parameter
    if (plat_device.device_id >= HAR_PAL_DEVICE_OUT_SPEAKER_WS ||
                        plat_device.device_id <= HAR_PAL_DEVICE_OUT_SPEAKER_ROAD_ADAS) {
     set_custom_parameter(data->vehicle_id, data->vehicledatatype);
    }
    else {
        fprintf(stdout, "Skip set_custom_parameter call for safety\n");
    }
    fprintf(stdout, "Enabling write\n");
    place_markers("kpi_value HarPalTest start playback");

    size = buffer_size_bytes(&plat_device);
    fprintf(stdout, "size = %d\n",size);
    buffer = malloc(size);

    if (buffer != NULL) {
        memset(buffer, 0 , size);
    } else {
        printf("Unable to allocate %d size\n", size);
        pthread_exit(NULL);
    }
    period_count = (plat_device.device_id == HAR_PAL_DEVICE_OUT_SPEAKER_WS) ? DB_Period_Count : LL_Period_Count;
    bytes = size/period_count;
    fprintf(stdout, "bytes = %d\n",bytes);

    playback_rate(&plat_device);

    do {
        num_read = fread(buffer, 1, bytes, data->file);
        if (num_read > 0) {
            written = try_play_bytes(&plat_device,buffer,bytes);
            if (written < 0) {
                fprintf(stdout, "Write Failed\n");
                break;
            } else if (written != num_read) {
                fprintf(stdout, "Partial write: expected %zu, wrote %d\n", num_read, written);
            }
        }
    } while ((num_read > 0) &&(!streamClose));

    free(buffer);
    place_markers("kpi_value HarPalTest done playing");
    fprintf(stdout, "Done Playing.\n");
    pthread_exit(NULL);
}

int main(int argc, char *argv[])
{
    FILE *file = NULL;
    struct riff_wave_header riff_wave_header;
    struct chunk_header chunk_header;
    struct chunk_fmt chunk_fmt;
    char *filename = NULL;
    int more_chunks = 1;
    long data_pointer = 0;
    uint32_t data_chunk_size = 0;
    int iter = 1;
    char *usecase = "s";
    char *id = "AUDIO_PARAM_ID_MUTE";
    char *key = "CYBER_MASTER_MUTE";
    int value = 0;
    float rvol = 0.0;
    const char *bus_address = NULL;
    const char *spkr_grp_avail = NULL;
    int status = 0;
    float vol = -3100.0;
    float getvol = -3100.0;
    Spatialization spt = Center;

    /* Capture-specific overrides — applied to mic_dev before Open_Capture_Device */
    uint32_t cap_sample_rate = 0;
    uint32_t cap_format      = 0;
    uint32_t cap_channels    = 0;
    int      cap_dur         = 60;

    if (argc < 2) {
        printf("Usage: %s file.wav [-v volume] [-usecase s|w|r|g|j|t|m|a|c]\n"
               "       %s -usecase c [-sr rate] [-ch ch] [-fmt bits] [-dur sec]\n",
               argv[0], argv[0]);
        return 1;
    }

    /* Pre-scan to determine usecase before requiring a WAV file */
    for (int i = 1; i < argc - 1; i++) {
        if (strcmp(argv[i], "-usecase") == 0) {
            usecase = argv[i + 1];
            break;
        }
    }

    bool is_capture = (usecase[0] == 'c');

    if (!is_capture) {
        filename = argv[1];
        if (filename == NULL) {
            printf("Invalid filename");
            return 1;
        }
        printf("filename: %s \n",filename);

        file = fopen(filename, "rb");
        if (!file) {
            printf("Unable to open file '%s'\n", filename);
            return 1;
        }

        place_markers("kpi_value HarPalTest started");

        fread(&riff_wave_header, sizeof(riff_wave_header), 1, file);
        if ((riff_wave_header.riff_id != ID_RIFF) ||
            (riff_wave_header.wave_id != ID_WAVE)) {
            printf("Error: '%s' is not a riff/wave file\n", filename);
            fclose(file);
            return 1;
        }

        do {
            fread(&chunk_header, sizeof(chunk_header), 1, file);

            switch (chunk_header.id) {
                case ID_FMT:
                    fread(&chunk_fmt, sizeof(chunk_fmt), 1, file);
                    /* If the format header is larger, skip the rest */
                    if (chunk_header.sz > sizeof(chunk_fmt))
                        fseek(file, chunk_header.sz - sizeof(chunk_fmt), SEEK_CUR);
                    break;
                case ID_DATA:
                    /* Stop looking for chunks */
                    more_chunks = 0;
                    data_pointer = ftell(file);
                    data_chunk_size = chunk_header.sz;
                    if (data_chunk_size <= 0){
                        fprintf(stdout,"Error: Data Size is Zero\n");
                        fclose(file);
                    }

                    break;
                default:
                    /* Unknown chunk, skip bytes */
                    fseek(file, chunk_header.sz, SEEK_CUR);
            }
        } while (more_chunks);
    }

     /* parse command line arguments */
    char **args = argv + (is_capture ? 1 : 2);
    while (*args) {
        if (strcmp(*args, "-v") == 0) {
            args++;
            if (*args)
                vol = atof(*args);
        } else if (strcmp(*args, "-usecase") == 0) {
            args++;
            if (*args)
                usecase = *args;
        } else if (strcmp(*args, "-spt") == 0) {
            args++;
            if (*args)
                spt = stringToEnum(*args);
        } else if (strcmp(*args, "-id") == 0) {
            args++;
            if (*args)
                id = *args;
        } else if (strcmp(*args, "-key") == 0) {
            args++;
            if (*args)
                key = *args;
        } else if (strcmp(*args, "-value") == 0) {
            args++;
            if (*args)
               value = atoi(*args);
        } else if (strcmp(*args, "-iter") == 0) {
            args++;
            if (*args)
               iter = atoi(*args);
        } else if (strcmp(*args, "-rvalue") == 0) {
            args++;
            if (*args)
               bus_address = *args;
        } else if (strcmp(*args, "-svalue") == 0) {
            args++;
            if (*args)
               spkr_grp_avail = *args;
        } else if (strcmp(*args, "-sr") == 0) {
            args++;
            if (*args)
                cap_sample_rate = (uint32_t)atoi(*args);
        } else if (strcmp(*args, "-ch") == 0) {
            args++;
            if (*args)
                cap_channels = (uint32_t)atoi(*args);
        } else if (strcmp(*args, "-fmt") == 0) {
            args++;
            if (*args) {
                if (strcmp(*args, "float") == 0)
                    cap_format = 32;
                else
                    cap_format = (uint32_t)atoi(*args);
            }
        } else if (strcmp(*args, "-dur") == 0) {
            args++;
            if (*args)
                cap_dur = atoi(*args);
        }
        if (*args)
            args++;
    }

    /* ---- Capture usecase ---- */
    if (is_capture) {
        PlatformAudioDevices mic_dev = get_audio_device("MIC_LAGVM2");
        if (mic_dev.device_id != HAR_PAL_DEVICE_IN_MIC) {
            fprintf(stderr, "MIC_LAGVM2 not found in device_manager.xml\n");
            return 1;
        }
        if (cap_sample_rate) mic_dev.sample_rate = cap_sample_rate;
        if (cap_channels)    mic_dev.channels    = cap_channels;
        if (cap_format)      mic_dev.format      = cap_format;

        if (Open_Capture_Device(&mic_dev)) {
            fprintf(stderr, "Open_Capture_Device failed\n");
            return 1;
        }

        for (int i = 0; i < iter && !streamClose; i++) {
            fprintf(stdout, "capture iteration=%d\n", i);
            sample_capture(&mic_dev, cap_dur);
        }

        StopAndCloseCapture(&mic_dev);
        return 0;
    }

    /* ---- Playback usecases ---- */
    PlatformAudioDevices welcome_dev = get_audio_device("WELCOME_SEQUENCE");

    if (cap_sample_rate) welcome_dev.sample_rate = cap_sample_rate;
    if (cap_format)      welcome_dev.format      = cap_format;
    if (cap_channels)    welcome_dev.channels    = cap_channels;

    if (Open_Device(&welcome_dev)) {
        fprintf(stdout, "Open_Device failed for WELCOME_SEQUENCE\n");
        goto close;
    }
    //for kpi measurement
    if (strcmp(usecase, "k") == 0)
        sample_write(&welcome_dev,file,data_pointer,iter,data_chunk_size);

   VehicleDataType vehicledatatype;
   strlcpy(vehicledatatype.key, key, MAX_ADDRESS_LEN);

   if (strcmp(key, "CYBER_MASTER_MUTE") == 0 ||
        strcmp(key, "TCU_MUTE") == 0 ||
        strcmp(key, "STATIC_POWER_LIMITATION") == 0 ||
        strcmp(key, "DELIVERY_MODE") == 0 ||
        strcmp(key, "PLAYBACK_STATUS") == 0) {
          vehicledatatype.value.integer_data = value;
    } else if (strcmp(key, "RESTORE_VOLUME") == 0) {
         if (bus_address) {
            vehicledatatype.value.string_data = malloc(strlen(bus_address)+1);
            if (!vehicledatatype.value.string_data) {
               fprintf(stdout, "Unable to initialise memory\n");
            }
            strlcpy(vehicledatatype.value.string_data, bus_address, strlen(bus_address)+1);
         } else {
            vehicledatatype.value.string_data = "BUS00_WS,-3100; BUS01_no_ASIL,-3100;";
            fprintf(stdout, "Error: Bus address not provided using default\n");
         }
    } else if (strcmp(key, "SPEAKER_GROUP_AVAILABILITY") == 0) {
         if (spkr_grp_avail) {
            vehicledatatype.value.string_data = malloc(strlen(spkr_grp_avail)+1);
            if (!vehicledatatype.value.string_data) {
               fprintf(stdout, "Unable to initialise memory\n");
            }
            strlcpy(vehicledatatype.value.string_data, spkr_grp_avail, strlen(spkr_grp_avail)+1);
         } else {
            vehicledatatype.value.string_data = "FL,0; FR,0; RL,0; RR,1";
            fprintf(stdout, "Error: spkr grp not provided using default\n");
         }
    } else {
        fprintf(stdout, "Error:Unsupported Key\n");
    }

    PlatformAudioDevices warn_dev = get_audio_device("WARN");
    PlatformAudioDevices swarn_dev = get_audio_device("SWARN");
    PlatformAudioDevices road_adas_dev = get_audio_device("ROAD-ADAS");

    if (cap_sample_rate) {
        warn_dev.sample_rate      = cap_sample_rate;
        swarn_dev.sample_rate     = cap_sample_rate;
        road_adas_dev.sample_rate = cap_sample_rate;
    }
    if (cap_format) {
        warn_dev.format      = cap_format;
        swarn_dev.format     = cap_format;
        road_adas_dev.format = cap_format;
    }
    if (cap_channels) {
        warn_dev.channels      = cap_channels;
        swarn_dev.channels     = cap_channels;
        road_adas_dev.channels = cap_channels;
    }

    if (Open_Device(&warn_dev)) {
        fprintf(stdout, "Open_Device failed for WARN\n");
        goto close;
    }

    if (Open_Device(&swarn_dev)) {
        fprintf(stdout, "Open_Device failed for SWARN\n");
        goto close;
    }

    if (Open_Device(&road_adas_dev)) {
        fprintf(stdout, "Open_Device failed for ROAD-ADAS\n");
        goto close;
    }

    if (argc > 1) {
        while (!streamClose) {
           switch (*usecase) {
            case 's' :
                fprintf(stdout, "WELCOME_SEQUENCE: device_id = %d, channels = %d\n",
                        welcome_dev.device_id, welcome_dev.channels);
                set_volume(&welcome_dev, vol);
                getvol = get_volume(&welcome_dev);
                fprintf(stdout, "\n get_volume  return : %f \n", getvol);
                set_spatialization(&welcome_dev, spt);
                set_custom_parameter(id, vehicledatatype);
                fprintf(stdout, "\n set_custom_parameter called\n");
                sample_write(&welcome_dev,file,data_pointer,iter,data_chunk_size);
                break;
            case 'g' :
                fprintf(stdout, "WELCOME_SEQUENCE: deviceId = %d, channels = %d\n", welcome_dev.device_id, welcome_dev.channels);
                set_volume(&welcome_dev, vol);
                set_spatialization(&welcome_dev, spt);

                fprintf(stdout, "WARN: device_id = %d channels = %d\n", warn_dev.device_id, warn_dev.channels);
                set_volume(&warn_dev, vol);
                set_spatialization(&warn_dev, spt);

                set_custom_parameter(id, vehicledatatype);
                fprintf(stdout, "\n set_custom_parameter called\n");
                set_custom_parameter(id, vehicledatatype);
                fprintf(stdout, "\n set_custom_parameter called\n");

                fprintf(stdout, "ROAD-ADAS: device_id = %d channels = %d\n", road_adas_dev.device_id, road_adas_dev.channels);
                set_volume(&road_adas_dev, vol);
                set_spatialization(&road_adas_dev, spt);
                set_custom_parameter(id, vehicledatatype);
                fprintf(stdout, "\n set_custom_parameter called\n");

                set_volume(&road_adas_dev, vol);
                set_spatialization(&road_adas_dev, spt);
                set_custom_parameter(id, vehicledatatype);
                fprintf(stdout, "\n set_custom_parameter called\n");
                break;
            case 'w' :
                fprintf(stdout, "WARN: device_id = %d channels = %d\n",
                        warn_dev.device_id, warn_dev.channels);
                set_volume(&warn_dev, vol);
                getvol = get_volume(&warn_dev);
                fprintf(stdout, "\n get_volume  return : %f \n", getvol);
                set_spatialization(&warn_dev, spt);
                set_custom_parameter(id, vehicledatatype);
                fprintf(stdout, "\n set_custom_parameter called\n");
                sample_write(&warn_dev,file,data_pointer,iter,data_chunk_size);
                break;
            case 'r' :
                fprintf(stdout, "ROAD-ADAS: device_id = %d channels = %d\n",
                        road_adas_dev.device_id, road_adas_dev.channels);
                set_volume(&road_adas_dev, vol);
                getvol = get_volume(&road_adas_dev);
                fprintf(stdout, "\n get_volume  return : %f \n", getvol);
                set_spatialization(&road_adas_dev, spt);
                set_custom_parameter(id, vehicledatatype);
                fprintf(stdout, "\n set_custom_parameter called\n");
                sample_write(&road_adas_dev,file,data_pointer,iter,data_chunk_size);
                break;
            case 'j' :
                fprintf(stdout, "WELCOME_SEQUENCE: device_id = %d, channels = %d\n", welcome_dev.device_id, welcome_dev.channels);
                getvol = get_volume(&welcome_dev);
                fprintf(stdout, "\n get_volume for welcome sequence return : %f \n", getvol);
                sample_write(&welcome_dev,file,data_pointer,iter,data_chunk_size);
                fprintf(stdout, "ROAD-ADAS: device_id = %d channels = %d\n", road_adas_dev.device_id, road_adas_dev.channels);
                set_volume(&road_adas_dev, vol);
                getvol = get_volume(&road_adas_dev);
                fprintf(stdout, "\n get_volume for Road adas return : %f \n", getvol);
                break;
            case 't' :
                fprintf(stdout, "SWARN: device_id = %d channels = %d\n", swarn_dev.device_id, swarn_dev.channels);
                set_volume(&swarn_dev, vol);
                getvol = get_volume(&swarn_dev);
                fprintf(stdout, "\n get_volume  return : %f \n", getvol);
                set_spatialization(&swarn_dev, spt);
                set_custom_parameter(id, vehicledatatype);
                fprintf(stdout, "\n set_custom_parameter called\n");
                sample_write(&swarn_dev,file,data_pointer,iter,data_chunk_size);
                break;
            case 'm' :
                pthread_t threads[MAX_PLAYBACK_DEVICES];
                PlaybackData pbData[MAX_PLAYBACK_DEVICES];
                VehicleDataType vehicledatatype1,vehicledatatype2,vehicledatatype3;

                strlcpy(pbData[0].AudioDeviceId,"WELCOME_SEQUENCE",MAX_ADDRESS_LEN);
                strlcpy(pbData[1].AudioDeviceId,"WARN",MAX_ADDRESS_LEN);
                strlcpy(pbData[2].AudioDeviceId,"ROAD-ADAS",MAX_ADDRESS_LEN);
                strlcpy(pbData[3].AudioDeviceId,"SWARN",MAX_ADDRESS_LEN);

                pbData[0].volume = -3600;
                pbData[1].volume = 0;
                pbData[2].volume = -2400;
                pbData[3].volume = -1200;

                pbData[0].value = FrontCenter;
                pbData[1].value = FrontLeft;
                pbData[2].value = RearRight;
                pbData[3].value = Center;

                strlcpy(vehicledatatype1.key, "CYBER_MASTER_MUTE", MAX_ADDRESS_LEN);
                vehicledatatype1.value.integer_data = 0;
                strlcpy(vehicledatatype3.key, "PLAYBACK_STATUS", MAX_ADDRESS_LEN);
                vehicledatatype3.value.integer_data = 1;
                strlcpy(vehicledatatype2.key, "RESTORE_VOLUME", MAX_ADDRESS_LEN);
                vehicledatatype2.value.string_data = "BUS00_WS,-3100; BUS01_no_ASIL,-3100;";

                pbData[0].vehicledatatype = vehicledatatype1;
                pbData[1].vehicledatatype = vehicledatatype2;
                pbData[2].vehicledatatype = vehicledatatype3;
                pbData[3].vehicledatatype = vehicledatatype1;

                pbData[0].vehicle_id = "AUDIO_PARAM_ID_MUTE";
                pbData[1].vehicle_id = "AUDIO_PARAM_ID_RES_VOL";
                pbData[2].vehicle_id = "AUDIO_PARAM_ID_WS";
                pbData[3].vehicle_id = "AUDIO_PARAM_ID_MUTE";

                for(int i = 0; i < MAX_PLAYBACK_DEVICES; i++){
                    pbData[i].file = file;
                    pthread_create(&threads[i],NULL,playback_multithread,&pbData[i]);
                }
                for(int i = 0; i < MAX_PLAYBACK_DEVICES; i++){
                    pthread_join(threads[i],NULL);
                }
                fclose(file);
                streamClose = 1;
                break;
            case 'a' :
                fprintf(stdout, "road_adas_dev.device_id = %d channels = %d\n", road_adas_dev.device_id, road_adas_dev.channels);

                set_volume(&road_adas_dev, vol);
                set_spatialization(&road_adas_dev, spt);
                set_custom_parameter(id, vehicledatatype);
                set_spatialization(&road_adas_dev, spt);
                fprintf(stdout, "\n set_custom_parameter called\n");
                // Launch and wait for custom parameter thread
                set_custom_parameter_mt();

                sample_write(&road_adas_dev, file, data_pointer, iter,data_chunk_size);
                break;
            default:
                fprintf(stdout, "Enter s,w,r,g to start the usecase or c to close the usecase\n");
                break;
            }
            streamClose = 1;
        }
    }

close:
    StopAndCloseUsecase(&welcome_dev);
    StopAndCloseUsecase(&road_adas_dev);
    StopAndCloseUsecase(&warn_dev);
    StopAndCloseUsecase(&swarn_dev);
    streamClose = 1;
    if (file)
        fclose(file);
    return status;
}
