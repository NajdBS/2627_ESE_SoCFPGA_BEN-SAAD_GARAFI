library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity hdmi_standalone is
    port (
        clk_50      : in    std_logic;
        clk_pix     : in    std_logic;
        reset_n     : in    std_logic;
        hdmi_tx_int : in    std_logic;
        i2c_scl     : inout std_logic;
        i2c_sda     : inout std_logic;
        i2c_ready   : out   std_logic;
        hdmi_tx_clk : out   std_logic;
        hdmi_tx_hs  : out   std_logic;
        hdmi_tx_vs  : out   std_logic;
        hdmi_tx_de  : out   std_logic;
        hdmi_tx_d   : out   std_logic_vector(23 downto 0)
    );
end entity;

architecture rtl of hdmi_standalone is
    signal x      : natural range 0 to 1279;
    signal y      : natural range 0 to 719;
    signal active : std_logic;
    signal rgb    : std_logic_vector(23 downto 0);
    signal x_u    : unsigned(10 downto 0);
    signal yg_u   : unsigned(7 downto 0);
begin
    u_i2c : entity work.adv7513_config
        port map (
            clk         => clk_50,
            reset_n     => reset_n,
            hdmi_tx_int => hdmi_tx_int,
            ready       => i2c_ready,
            i2c_scl     => i2c_scl,
            i2c_sda     => i2c_sda
        );

    u_gen : entity work.hdmi_generator
        generic map (PIXEL_LATENCY => 1)
        port map (
            clk         => clk_pix,
            reset_n     => reset_n,
            o_x         => x,
            o_y         => y,
            o_active    => active,
            o_new_frame => open,
            o_hs        => hdmi_tx_hs,
            o_vs        => hdmi_tx_vs,
            o_de        => hdmi_tx_de
        );

    x_u  <= to_unsigned(x, 11);
    yg_u <= to_unsigned(y - 480, 8) when y >= 480 else (others => '0');

    hdmi_tx_clk <= clk_pix;
    hdmi_tx_d   <= rgb;

    -- Mire 720p60 sans division : bordure blanche + 8 barres de couleurs + degrade
    process (clk_pix, reset_n)
    begin
        if reset_n = '0' then
            rgb <= (others => '0');
        elsif rising_edge(clk_pix) then
            if active = '0' then
                rgb <= x"000000";
            elsif x < 4 or x >= 1276 or y < 4 or y >= 716 then
                rgb <= x"FFFFFF";
            elsif y < 480 then
                if x < 160 then
                    rgb <= x"FFFFFF"; -- Blanc
                elsif x < 320 then
                    rgb <= x"FFFF00"; -- Jaune
                elsif x < 480 then
                    rgb <= x"00FFFF"; -- Cyan
                elsif x < 640 then
                    rgb <= x"00FF00"; -- Vert
                elsif x < 800 then
                    rgb <= x"FF00FF"; -- Magenta
                elsif x < 960 then
                    rgb <= x"FF0000"; -- Rouge
                elsif x < 1120 then
                    rgb <= x"0000FF"; -- Bleu
                else
                    rgb <= x"202020"; -- Gris fonce
                end if;
            else
                rgb <= std_logic_vector(x_u(9 downto 2)) &
                       std_logic_vector(yg_u) &
                       x"80";
            end if;
        end if;
    end process;
end architecture;
