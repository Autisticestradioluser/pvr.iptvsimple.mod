/*
 *  Copyright (C) 2005-2020 Team Kodi
 *  https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSE.md for more information.
 */

#pragma once

#include "ChannelGroups.h"
#include "data/EpgEntry.h"
#include "data/EpgGenre.h"
#include "data/MediaEntry.h"

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <kodi/addon-instance/pvr/Recordings.h>

namespace iptvsimple
{
  class ATTR_DLL_LOCAL Media
  {
  public:
    Media(std::shared_ptr<iptvsimple::InstanceSettings>& settings);
    ~Media();

    // Converts the entries in [first, first + count) and returns how many were written.
    // Used to hand the recordings to Kodi in chunks without holding a converted copy of
    // the whole playlist in memory at once.
    size_t GetMediaChunk(size_t first, size_t count, std::vector<kodi::addon::PVRRecording>& kodiRecordings);
    void ShrinkToFit();
    void ClearFolderTitleCounts();
    int GetNumMedia() const;
    void Clear();
    const data::MediaEntry GetMediaEntry(const kodi::addon::PVRRecording& mediaEntry);
    const std::string GetMediaEntryURL(const kodi::addon::PVRRecording& mediaEntry);
    bool HasMediaEntry(const std::string& id, const std::string& displayName) const;

    bool AddMediaEntry(iptvsimple::data::MediaEntry& entry, std::vector<int>& groupIdList, iptvsimple::ChannelGroups& channelGroups, bool channelHadGroups);

    void SetGenreMappings(std::vector<iptvsimple::data::EpgGenre>& genreMappings);

    // Accessors used by the EPG to match and merge programme data into media entries.
    std::string_view GetTvgId(size_t index) const;
    std::string_view GetTvgName(size_t index) const;
    std::string_view GetM3UName(size_t index) const;
    int GetTvgShift(size_t index) const;
    void UpdateFromEpg(size_t index, const data::EpgEntry& epgEntry, const std::vector<data::EpgGenre>& genreMappings);

  private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
    std::shared_ptr<iptvsimple::InstanceSettings> m_settings;
  };
} //namespace iptvsimple
