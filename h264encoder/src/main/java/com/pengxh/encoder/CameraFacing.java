package com.pengxh.encoder;

public enum CameraFacing {
    FRONT(0),
    BACK(1);

    private final int value;

    CameraFacing(int value) {
        this.value = value;
    }

    public int getValue() {
        return value;
    }
}
