r = []
r << Time.at(0).utc_offset
ENV['TZ'] = 'UTC'; r << Time.at(0).utc_offset << Time.now.zone
ENV['TZ'] = 'Asia/Tokyo'; r << Time.at(0).utc_offset << Time.now.zone << Time.local(2020, 1, 1).utc_offset
ENV.update('TZ' => 'America/New_York'); r << Time.at(0).utc_offset << Time.local(2020, 7, 1).utc_offset
ENV.delete('TZ'); r << Time.at(0).utc_offset
ENV.replace(ENV.to_h.merge('TZ' => 'Europe/London')); r << Time.at(0).utc_offset
ENV['TZ'] = nil; r << Time.at(0).utc_offset
p r
