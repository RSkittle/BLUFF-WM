const std = @import("std");

pub const Rect = struct {
    x: i32,
    y: i32,
    width: u32,
    height: u32,
};

pub const Layout = struct {
    gap: u32 = 8,
    count: usize = 0,
    center: i32 = 0,

    pub fn geometry(self: Layout, output: Rect, index: usize) Rect {
        if (self.count == 0) return output;
        const columns = @max(@as(u32, 1), self.count);
        const visible_columns = @min(columns, 4);
        const column_width = output.width / visible_columns;
        const width = @max(column_width, 320);
        const step = width + self.gap;
        const x = output.x + @as(i32, @intCast(index)) * @as(i32, @intCast(step));
        return .{
            .x = x,
            .y = output.y + @as(i32, @intCast(self.gap)),
            .width = width -| self.gap * 2,
            .height = output.height -| self.gap * 2,
        };
    }

    pub fn next(self: Layout, current: usize) usize {
        if (self.count == 0) return 0;
        return (current + 1) % self.count;
    }

    pub fn previous(self: Layout, current: usize) usize {
        if (self.count == 0) return 0;
        return if (current == 0) self.count - 1 else current - 1;
    }

    pub fn moveIndex(self: Layout, current: usize, direction: i32) usize {
        if (self.count == 0) return 0;
        if (direction < 0) return self.previous(current);
        return self.next(current);
    }
};

test "layout cycles focus" {
    const layout = Layout{ .count = 3 };
    try std.testing.expectEqual(@as(usize, 1), layout.next(0));
    try std.testing.expectEqual(@as(usize, 2), layout.next(1));
    try std.testing.expectEqual(@as(usize, 0), layout.next(2));
    try std.testing.expectEqual(@as(usize, 2), layout.previous(0));
}

test "layout returns usable output geometry" {
    const layout = Layout{ .count = 1, .gap = 8 };
    const rect = layout.geometry(.{ .x = 0, .y = 0, .width = 1920, .height = 1080 }, 0);
    try std.testing.expect(rect.width > 0);
    try std.testing.expect(rect.height > 0);
}
