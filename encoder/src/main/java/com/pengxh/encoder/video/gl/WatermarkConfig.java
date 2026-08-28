package com.pengxh.encoder.video.gl;

public class WatermarkConfig {
    private final String company;
    private final String location;
    private final boolean showTime;
    private final boolean enabled;

    private WatermarkConfig(Builder b) {
        this.company = b.company;
        this.location = b.location;
        this.showTime = b.showTime;
        this.enabled = b.enabled;
    }

    public String getCompany() {
        return company;
    }

    public String getLocation() {
        return location;
    }

    public boolean isShowTime() {
        return showTime;
    }

    public boolean isEnabled() {
        return enabled;
    }

    public static class Builder {
        private String company = "";
        private String location = "";
        private boolean showTime = true;
        private boolean enabled = false;

        public Builder setCompany(String company) {
            this.company = company;
            return this;
        }

        public Builder setLocation(String location) {
            this.location = location;
            return this;
        }

        public Builder setShowTime(boolean showTime) {
            this.showTime = showTime;
            return this;
        }

        public Builder setEnabled(boolean enabled) {
            this.enabled = enabled;
            return this;
        }

        public WatermarkConfig build() {
            return new WatermarkConfig(this);
        }
    }
}
