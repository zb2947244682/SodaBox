#include "bili.h"
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
namespace bili {
namespace {
struct Track {
    ComPtr<IMFSourceReader> reader;
    ComPtr<IMFSample> sample;
    DWORD stream{}, index{};
    LONGLONG time{};
    void open(const fs::path& file, IMFSinkWriter* sink, bool video, bool mp3) {
        check(MFCreateSourceReaderFromURL(file.c_str(), nullptr, &reader));
        stream = video ? MF_SOURCE_READER_FIRST_VIDEO_STREAM : MF_SOURCE_READER_FIRST_AUDIO_STREAM;
        ComPtr<IMFMediaType> input;
        check(reader->GetCurrentMediaType(stream, &input));
        GUID subtype{};
        check(input->GetGUID(MF_MT_SUBTYPE, &subtype));
        need(subtype == (video ? MFVideoFormat_H264 : MFAudioFormat_AAC));
        auto output = input;
        if (mp3) {
            ComPtr<IMFMediaType> pcm;
            check(MFCreateMediaType(&pcm));
            check(pcm->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio));
            check(pcm->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM));
            check(reader->SetCurrentMediaType(stream, nullptr, pcm.Get()));
            check(reader->GetCurrentMediaType(stream, &input));
            check(MFCreateMediaType(&output));
            check(output->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio));
            check(output->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_MP3));
            check(output->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 2));
            check(output->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, 44100));
            check(output->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, 24000));
            check(output->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, 1));
        }
        check(sink->AddStream(output.Get(), &index));
        check(sink->SetInputMediaType(index, input.Get(), nullptr));
    }
    void next(const Cancel& cancel) {
        sample.Reset();
        while (!sample) {
            need(!*cancel);
            DWORD flags{};
            check(reader->ReadSample(stream, 0, nullptr, &flags, &time, &sample));
            need(!(flags & (MF_SOURCE_READERF_ERROR | MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED)));
            if (flags & MF_SOURCE_READERF_ENDOFSTREAM)
                break;
        }
    }
};
} // namespace
void convert(const fs::path& video, const fs::path& audio, const fs::path& out, const Cancel& cancel) {
    check(MFStartup(MF_VERSION));
    Finally shutdown{[] { MFShutdown(); }};
    ComPtr<IMFSinkWriter> sink;
    ComPtr<IMFAttributes> attrs;
    check(MFCreateAttributes(&attrs, 1));
    check(attrs->SetUINT32(MF_SINK_WRITER_DISABLE_THROTTLING, TRUE));
    check(MFCreateSinkWriterFromURL(out.c_str(), nullptr, attrs.Get(), &sink));
    Track a, v;
    if (!video.empty())
        v.open(video, sink.Get(), true, false);
    bool mp3 = video.empty();
    if (!audio.empty())
        a.open(audio, sink.Get(), false, mp3);
    check(sink->BeginWriting());
    if (a.reader)
        a.next(cancel);
    if (v.reader)
        v.next(cancel);
    need((!a.reader || a.sample) && (!v.reader || v.sample) && (a.sample || v.sample));
    // Ignore overlapping decoded AAC buffers at DASH fragment boundaries.
    LONGLONG until = 0;
    while (a.sample || v.sample) {
        auto& t = (!a.sample || (v.sample && v.time <= a.time)) ? v : a;
        if (!mp3 || t.time >= until) {
            LONGLONG duration{};
            if (mp3) {
                check(t.sample->GetSampleDuration(&duration));
                until = t.time + duration / 2;
            }
            check(sink->WriteSample(t.index, t.sample.Get()));
        }
        t.next(cancel);
    }
    check(sink->Finalize());
}
} // namespace bili
